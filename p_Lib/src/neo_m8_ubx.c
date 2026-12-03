#include "neo_m8_ubx.h"
#include <string.h> //memset(), memcpy() and memmove()
#include <stddef.h> // offsefof()
#include "gpio.h"
#include "stm32g0b1xx.h"

/* Preserve the latest UART error for debugger inspection. */
volatile uint32_t gpsLastUartErrors = 0U;

/* Preserve DMA's remaining count BEFORE error recovery resets it. */
volatile uint32_t gpsDmaRemainingAtError = 0U;

//Latest checksum-validated NAV-PVT payload
volatile UBX_NAV_PVT_t NEO_M8_PVT;

//Reception counters and validity flags.
volatile NEO_M8_Stats_t NEO_M8_Stats;

//A char array with size 1 is valid.
// A char array with size -1 causes a compilation error.
//Therefore, compilation stops if our structure layout is wrong.

typedef char pvt_size_must_be_92[(sizeof(UBX_NAV_PVT_t) == 92U) ? 1:-1];

typedef char pvt_lon_offset[
    (offsetof(UBX_NAV_PVT_t, lon) == 24U) ? 1 : -1
];


//Temporary storage for one possible NAV-PVT frame.
static uint8_t frame[UBX_PVT_FRAME_LEN];

//Number of bytes currently stored in frame.
static uint16_t used;

/**
 * @brief 
 * Recalculate whether the latest navigation data is usable
 * This also runs when no new bytes arrive, so old data can becoma stale.
 * @param now 
 */
static void Freshness(uint32_t now)
{
    //Fresh requires: We have accepted a packet and Its age is within our limit
    NEO_M8_Stats.Fresh = (uint8_t)(NEO_M8_Stats.HasPvt &&
       (uint32_t)( now - NEO_M8_Stats.LastPvtMs)<=NEO_M8_STALE_MS);


     /*
     * Position requires:
     * - fresh data;
     * - bit 0 of flags, gnssFixOK, set;
     * - fix type 2, 3, or 4;
     * - coordinates inside their physical ranges.
     *
     * Latitude/longitude are stored as degrees multiplied by 10^7.
     */
    NEO_M8_Stats.PositionValid = (uint8_t)(
        NEO_M8_Stats.Fresh &&
        (NEO_M8_PVT.flags & 1U) &&
        (NEO_M8_PVT.fixType >= 2U &&
         NEO_M8_PVT.fixType <= 4U) &&
        NEO_M8_PVT.lat >= -900000000 &&
        NEO_M8_PVT.lat <=  900000000 &&
        NEO_M8_PVT.lon >= -1800000000 &&
        NEO_M8_PVT.lon <=  1800000000
    );


    /*
     * valid bits:
     * bit 0 = validDate
     * bit 1 = validTime
     * bit 2 = fullyResolved
     *
     * 7 is binary 00000111.
     * Therefore, (valid & 7) == 7 requires all three bits.
     *
     * The remaining comparisons are basic field-range checks.
     * This does not yet perform complete calendar normalization.
     *
     * second=60 is allowed because UTC can contain a leap second.
     */
    NEO_M8_Stats.UtcValid = (uint8_t)(
        NEO_M8_Stats.Fresh &&
        (NEO_M8_PVT.valid & 7U) == 7U &&
        NEO_M8_PVT.year >= 1980U &&
        NEO_M8_PVT.month >= 1U &&
        NEO_M8_PVT.month <= 12U &&
        NEO_M8_PVT.day >= 1U &&
        NEO_M8_PVT.day <= 31U &&
        NEO_M8_PVT.hour < 24U &&
        NEO_M8_PVT.minute < 60U &&
        NEO_M8_PVT.second <= 60U
    );
}

/**
 * @brief 
 * Reset the parser and its published data during initialization.
 */
static void ResetParser(void)
{
    used = 0U;
    /*
     * Fill the complete navigation structure with zero bytes.
     * sizeof obtains its size automatically.
     *
     * The cast permits memset to initialize this volatile object.
     * This runs during initialization, without concurrent readers.
     */
    memset((void *)&NEO_M8_PVT, 0, sizeof NEO_M8_PVT);

    /* Clear all diagnostic counters and flags. */
    memset((void *)&NEO_M8_Stats, 0, sizeof NEO_M8_Stats);
  

}

/**
 *  Remove only the first byte of our candidate.
 *
 * We do not discard the entire candidate because a valid packet
 * might begin somewhere inside the bytes already collected.
 *
 */
 static void DropFirst(void)
{
    /* One fewer byte remains after dropping the first byte. */
    --used;

    /*
     * Move the remaining bytes one position toward the beginning.
     *
     * memmove handles overlapping source/destination memory.
     * memcpy would not be appropriate for this overlapping move.
     */
    memmove(frame, frame + 1, used);
}

/**
 * @brief 
 * Give the parser one received byte.
 * It searches for:
 * B5 62 01 07 5C 00 ...92 payload bytes... CK_A CK_B
 * 0x5C is hexadecimal for 92.
 * @param byte 
 * @param now 
 */
static void Feed(uint8_t byte, uint32_t now)
{
    uint16_t i;              /* Index used while calculating the checksum. */
    uint8_t a, b;            /* Two UBX checksum accumulators. */
    UBX_NAV_PVT_t decoded;   /* Temporary decoded payload. */

    /* Count every byte passed through this parser. */
    ++NEO_M8_Stats.BytesProcessed;

    /* Record when this byte was processed by the STM32. */
    NEO_M8_Stats.LastByteMs = now;

    /*
     * Store the byte at the next free position, then increment used.
     *
     * The parser below always resolves a full 100-byte candidate,
     * so used is less than 100 when the next byte is appended.
     */
    frame[used++] = byte;

    /* Continue examining the candidate while any bytes remain. */
    while (used)
    {
        /* A UBX packet must begin with 0xB5. */
        if (frame[0] != 0xB5U)
        {
            DropFirst();  /* Remove a byte that cannot start a packet. */
            continue;     /* Examine the new first byte. */
        }

        /* We cannot check the second sync byte until it arrives. */
        if (used < 2U)
        {
            return;
        }

        /* The second sync byte must be 0x62. */
        if (frame[1] != 0x62U)
        {
            DropFirst();  /* Preserve later bytes for another attempt. */
            continue;
        }

        /*
         * The complete header occupies six bytes.
         * Wait until class, ID, and length have all arrived.
         */
        if (used < 6U)
        {
            return;
        }

        /*
         * Accept only:
         * class = 0x01: NAV
         * ID    = 0x07: PVT
         * length low byte  = 92
         * length high byte = 0
         *
         * UBX stores the length low byte first.
         */
        if (frame[2] != 1U ||
            frame[3] != 7U ||
            frame[4] != 92U ||
            frame[5] != 0U)
        {
            /* Count a header candidate that does not match NAV-PVT. */
            ++NEO_M8_Stats.OtherHeaders;

            /* Move forward one byte and resume searching. */
            DropFirst();
            continue;
        }

        /* Correct header, but we still need the complete packet. */
        if (used < UBX_PVT_FRAME_LEN)
        {
            return;
        }

        /* Start checksum calculation from zero. */
        a = 0U;
        b = 0U;

        /*
         * Checksum covers frame bytes 2 through 97:
         * class, ID, length, and payload.
         *
         * It excludes both sync bytes and both checksum bytes.
         */
        for (i = 2U; i < 98U; ++i)
        {
            /* Add the current byte, retaining the lowest 8 bits. */
            a = (uint8_t)(a + frame[i]);

            /* Add the updated first accumulator to the second. */
            b = (uint8_t)(b + a);
        }

        /* Compare calculated checksums with the received checksums. */
        if (a != frame[98] || b != frame[99])
        {
            /* This candidate is corrupt or incorrectly aligned. */
            ++NEO_M8_Stats.ChecksumErrors;

            /* Search inside the retained bytes for another start. */
            DropFirst();
            continue;
        }

        /*
         * The packet passed header, length, and checksum checks.
         *
         * Payload begins at offset 6, immediately after the header.
         * Copy exactly the size of UBX_NAV_PVT_t: 92 bytes.
         *
         * This layout matches the little-endian STM32 target.
         */
        memcpy(&decoded, frame + 6, sizeof decoded);

        /*
         * Publish the new navigation snapshot.
         *
         * Only main-loop code writes this structure.
         * Do not read it concurrently from an interrupt.
         */
        NEO_M8_PVT = decoded;

        /* Count this accepted packet. */
        ++NEO_M8_Stats.PvtPackets;

        /* We now have a packet from which validity can be evaluated. */
        NEO_M8_Stats.HasPvt = 1U;

        /*
         * Record STM32 processing time.
         * This is not the GPS measurement timestamp or a PPS timestamp.
         */
        NEO_M8_Stats.LastPvtMs = now;

        /* The complete candidate has been consumed. */
        used = 0U;

        /* Evaluate the new packet's freshness and validity flags. */
        Freshness(now);
    }
}

#ifdef NEO_M8_HOST_TEST

/**
 * @brief 
 * Computer-side tests call the parser without STM32 hardware.
 */
void NEO_M8_TestReset(void)
{
    ResetParser();
}

void NEO_M8_TestFeed(uint8_t byte, uint32_t now)
{
    Feed(byte, now);
}

void NEO_M8_TestFreshness(uint32_t now)
{
    Freshness(now);
}

#else

//DMA modifies this memory independently of normal CPU instructions.
//volatile makes CPU reads fetch the current memory contents.
volatile uint8_t rx_buffer[NEO_M8_RX_SIZE];

//Pointer to the USART peripheral used by this library.
static USART_TypeDef *gps_uart;

//Index of the next DMA-buffer byte the CPU should consume.
static uint16_t consumed;

// Millisecond time of the previous Process() call. 
static uint32_t last_service;

// Indicates whether a previous Process() call exists.
static uint8_t have_service;



// Find the DMA producer's current position in the circular buffer.
static uint16_t Producer(void)
{
    /*
     * CNDTR is the number of transfers remaining.
     *
     * Example:
     * size = 2048, remaining = 2040 -> 8 bytes received.
     *
     * Modulo maps the end boundary, 2048, back to index 0.
     */
    return (uint16_t)(
        (NEO_M8_RX_SIZE - DMA1_Channel2->CNDTR) % NEO_M8_RX_SIZE
    );
}

//Discard pending data when its continuity cannot be trusted
static void Discard(void)
{
    /* Catch the reader up to the current DMA write position. */
    consumed = Producer();

    /* Remove any partially assembled packet. */
    used = 0U;

    /*
     * Require another accepted packet before reporting usable data.
     * Keep the old raw PVT values available for debugging.
     */
    NEO_M8_Stats.HasPvt = 0U;
}



/* Configure USART3 and circular DMA reception. */
uint8_t NEO_M8_Init(USART_TypeDef *uart, uint32_t uart_clock_hz)
{
    /* Start with cleared navigation data and counters. */
    ResetParser();

    /* Mark the hardware interface as unavailable until validated. */
    gps_uart = 0;

    /*
     * This implementation deliberately supports USART3 only.
     *
     * At 16-times oversampling, 115200 baud needs a clock
     * of at least 16 * 115200 = 1843200 Hz.
     */
    //if (uart != USART3 || uart_clock_hz < 1843200U)
    //{
    //    return 0U;
    //}

    /* Remember the accepted USART register-block pointer. */
    gps_uart = uart;

    /* Supply a clock to USART3. */
    RCC->APBENR1 |= RCC_APBENR1_USART3EN;
    RCC->APBENR2 |= RCC_APBENR1_USART2EN;

    /* Supply a clock to DMA1. */
    RCC->AHBENR |= RCC_AHBENR_DMA1EN;

    /* Read back the register after enabling the peripheral clock. */
    (void)RCC->AHBENR;

    /*
     * Clear USART3SEL to select PCLK as the USART3 clock source.
     * uart_clock_hz must therefore describe the actual PCLK.
     */
    RCC->CCIPR &= ~RCC_CCIPR_USART3SEL;

    /*
     * Disable the USART and clear previous mode settings.
     * Default word length/parity/oversampling give 8-bit,
     * no-parity operation with 16-times oversampling.
     */
    uart->CR1 = 0U;

    /* Clear special modes and select one stop bit. */
    uart->CR2 = 0U;

    /* Clear flow-control and DMA settings before configuring them. */
    uart->CR3 = 0U;

    /* USART clock prescaler = divide by 1. */
    uart->PRESC = 0U;

    /*
     * Compute the baud divisor, rounded to the nearest integer.
     *
     * 57600 is half of 115200.
     * At 64 MHz the resulting BRR value is 556.
     */
    uart->BRR = (uart_clock_hz + 57600U) / 115200U;

    /*
     * Clear old error flags by writing their clear bits:
     * ORE = overrun, FE = framing, NE = noise, PE = parity.
     */
    uart->ICR = USART_ICR_ORECF |
                USART_ICR_FECF |
                USART_ICR_NECF |
                USART_ICR_PECF;

    /* Discard any old unread data in the receive register. */
    uart->RQR = USART_RQR_RXFRQ;

    /*
     * Disable DMA channel 2 and clear its previous configuration.
     * This channel must belong exclusively to this GPS library.
     */
    DMA1_Channel2->CCR = 0U;

    /*
     * Route USART3_RX requests to DMA1 channel 2.
     *
     * DMAMUX channels are numbered from zero:
     * DMAMUX channel 1 corresponds to DMA channel 2.
     *
     * USART3_RX request number is 54.
     */
    DMAMUX1_Channel1->CCR = 54U;

    /*
     * Peripheral source address: USART receive-data register.
     *
     * & obtains its address.
     * uintptr_t converts the pointer to an integer address.
     * The DMA address register is 32 bits on this STM32.
     */
    DMA1_Channel2->CPAR = (uint32_t)(uintptr_t)&uart->RDR;

    /* Memory destination address: the start of our receive buffer. */
    DMA1_Channel2->CMAR = (uint32_t)(uintptr_t)rx_buffer;

    /* Receive 2048 bytes before the circular transfer wraps. */
    DMA1_Channel2->CNDTR = NEO_M8_RX_SIZE;

    /* Clear all old interrupt/status flags belonging to channel 2. */
    DMA1->IFCR = DMA_IFCR_CGIF2;

    /*
     * MINC: increment the memory address after each byte.
     * CIRC: reload and continue from the start after 2048 bytes.
     * PL_1: high DMA channel priority.
     * EN: enable this DMA channel.
     *
     * Unset bits leave:
     * - peripheral-to-memory direction;
     * - fixed peripheral address;
     * - byte-sized peripheral and memory transfers;
     * - DMA interrupts disabled.
     */
    DMA1_Channel2->CCR = DMA_CCR_MINC |
                         DMA_CCR_CIRC |
                         DMA_CCR_PL_1 |
                         DMA_CCR_EN;

    /* CPU begins reading at the start of the DMA buffer. */
    consumed = 0U;

    /* No partially assembled packet exists. */
    used = 0U;

    /* No previous Process() timestamp exists yet. */
    have_service = 0U;

    /* Allow received UART bytes to generate DMA requests. */
    uart->CR3 = USART_CR3_DMAR;

    /*
     * RE: enable receiving.
     * TE: enable transmitting.
     * UE: enable the USART itself.
     *
     * Transmitting is available for future commands;
     * this test does not send receiver-configuration commands.
     */
    uart->CR1 = USART_CR1_RE |
                USART_CR1_TE |
                USART_CR1_UE;

    /* Expose successful initialization in Watch. */
    NEO_M8_Stats.InitOK = 1U;

    /* Tell the caller initialization succeeded. */
    return 1U;
}



/* Called continuously from the main loop. */
uint8_t NEO_M8_Process(uint32_t now_ms)
{
    uint16_t end;  /* Snapshot of DMA's current producer position. */

    /* Remember the accepted count before processing this batch. */
    uint32_t before = NEO_M8_Stats.PvtPackets;

    uint32_t errors;  /* UART error bits observed during this call. */

    /* Do nothing if initialization did not establish a USART. */
    if (!gps_uart)
    {
        return 0U;
    }

    /*
     * A previous service call must exist before checking its age.
     *
     * If too much time passed, DMA might have overwritten unread data.
     * Discard the ambiguous data instead of treating it as continuous.
     */
    if (have_service &&
        (uint32_t)(now_ms - last_service) > NEO_M8_SERVICE_LIMIT_MS)
    {
        /* Count this missed service deadline. */
        ++NEO_M8_Stats.ServiceGaps;

        /* Reset reception continuity and partial packet assembly. */
        Discard();
    }

    /* Future calls can now compare against this call's timestamp. */
    have_service = 1U;

    /* Save the current service timestamp. */
    last_service = now_ms;

    /* Read only the error bits we care about from the UART status. */
    errors = gps_uart->ISR &
             (USART_ISR_ORE |
              USART_ISR_FE |
              USART_ISR_NE |
              USART_ISR_PE);

    /* Recover if either the UART or DMA reports an error. */
    if (errors || (DMA1->ISR & DMA_ISR_TEIF2))
    {
        /* Count this observation of one or more UART errors. */
        if (errors)
        {
            /* Save exactly which UART error flags were present. */
            gpsLastUartErrors = errors;

             /* Capture reception progress before restarting DMA. */
             gpsDmaRemainingAtError = DMA1_Channel2->CNDTR;

            ++NEO_M8_Stats.UartErrors;
        }

        /* Count a DMA channel-2 transfer error if present. */
        if (DMA1->ISR & DMA_ISR_TEIF2)
        {
            ++NEO_M8_Stats.DmaErrors;
        }

        /* Stop DMA while restoring its transfer counter. */
        DMA1_Channel2->CCR &= ~DMA_CCR_EN;

        /* Clear the UART's error flags. */
        gps_uart->ICR = USART_ICR_ORECF |
                        USART_ICR_FECF |
                        USART_ICR_NECF |
                        USART_ICR_PECF;

        /* Flush any unread UART receive byte. */
        gps_uart->RQR = USART_RQR_RXFRQ;

        /* Restart the circular buffer from its beginning. */
        DMA1_Channel2->CNDTR = NEO_M8_RX_SIZE;

        /* Clear channel-2 DMA status flags. */
        DMA1->IFCR = DMA_IFCR_CGIF2;

        /* Restart the CPU reader at the same beginning. */
        consumed = 0U;

        /* Discard a possibly damaged partial packet. */
        used = 0U;

        /* Require a new accepted packet before reporting valid data. */
        NEO_M8_Stats.HasPvt = 0U;

        /* Resume DMA reception. */
        DMA1_Channel2->CCR |= DMA_CCR_EN;
    }

    /*
     * Snapshot the DMA producer position once.
     *
     * Bytes arriving after this snapshot are handled next time.
     * We do not keep chasing DMA indefinitely inside this call.
     */
    end = Producer();

    /* Process unread bytes up to that captured position. */
    while (consumed != end)
    {
        /* Copy the next received byte out of DMA memory. */
        uint8_t byte = rx_buffer[consumed];

        /* Advance the reader and wrap from index 2047 back to 0. */
        consumed = (uint16_t)(
            (consumed + 1U) % NEO_M8_RX_SIZE
        );

        /* Give this byte to the NAV-PVT stream parser. */
        Feed(byte, now_ms);
    }

    /*
     * Update age-based flags even if no packet arrived.
     * Otherwise, an old valid fix could remain marked fresh forever.
     */
    Freshness(now_ms);

    /* Return 1 only if at least one packet was accepted this call. */
    return (uint8_t)(NEO_M8_Stats.PvtPackets != before);
}

#endif