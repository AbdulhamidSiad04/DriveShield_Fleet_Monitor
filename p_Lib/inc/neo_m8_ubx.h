#ifndef NEO_M8_UBX_H
#define NEO_M8_UBX_H

#include <stdint.h>
#include "stm32g0b1xx.h"


//Structure padding was required (refmanual, 32.3, p169)
#pragma pack(push, 1)

//The PVT provides a combined pos, vel, and time sol.
//The payload length is defined as 92 bytes.

typedef struct {
    uint32_t iTOW;         /* GPS time of week of the navigation epoch */
    uint16_t year;         /* UTC year */
    uint8_t  month;        /* UTC month */
    uint8_t  day;          /* UTC day */
    uint8_t  hour;         /* UTC hour */
    uint8_t  minute;       /* UTC minute */
    uint8_t  second;       /* UTC second */
    uint8_t  valid;        /* Validity flags */
    uint32_t tAcc;         /* Time accuracy estimate */
    int32_t  nano;         /* Fractional UTC time representing nanoseconds */
    uint8_t  fixType;      /* GNSS fix type (0: no fix, 3: 3D fix) */
    uint8_t  flags;        /* Fix status flags */
    uint8_t  flags2;       /* Additional flags */
    uint8_t  numSV;        /* Number of satellites used in the navigation solution */
    int32_t  lon;          /* Longitude, scaled by 1e-7 */
    int32_t  lat;          /* Latitude, scaled by 1e-7 */
    int32_t  height;       /* Height above ellipsoid */
    int32_t  hMSL;         /* Height above mean sea level */
    uint32_t hAcc;         /* Horizontal accuracy estimate */
    uint32_t vAcc;         /* Vertical accuracy estimate */
    int32_t  velN;         /* North velocity */
    int32_t  velE;         /* East velocity */
    int32_t  velD;         /* Down velocity */
    int32_t  gSpeed;       /* Ground speed (2D) */
    int32_t  headMot;      /* Heading of motion */
    uint32_t sAcc;         /* Speed accuracy estimate */
    uint32_t headAcc;      /* Heading accuracy estimate */
    uint16_t pDOP;         /* Position DOP */
    uint8_t  flags3;       /* Additional flags */
    uint8_t  reserved1[5]; /* Reserved bytes for payload alignment */
    int32_t  headVeh;      /* Heading of vehicle */
    int16_t  magDec;       /* Magnetic declination */
    uint16_t magAcc;       /* Magnetic declination accuracy */
} UBX_NAV_PVT_t;

#pragma pack(pop)

//The total UBX message size is 100 bytes (92 payload + 8 framing bytes)
#define UBX_PVT_FRAME_LEN 100


//DMA receives into this larger circular buffer
#define NEO_M8_RX_SIZE 2048U 

//Maximum permitted time between calls to NEO_M8_Process() for the purpose of service deadline
#define NEO_M8_SERVICE_LIMIT_MS 100U

//Previously received navigation solution becomes stale when no new valid NAV-PVT has arrived for more than 2500 ms.
#define NEO_M8_STALE_MS 2500U

//Diagnostic information for Watch and debug output
typedef struct
{
    uint32_t BytesProcessed;  /* Bytes passed into our packet parser. */
    uint32_t PvtPackets;      /* Accepted NAV-PVT packets. */
    uint32_t ChecksumErrors;  /* NAV-PVT candidates with bad checksums. */
    uint32_t OtherHeaders;    /* UBX-looking headers that are not our PVT format. */

    uint32_t UartErrors;      /* Observed UART error occurrences. */
    uint32_t DmaErrors;       /* Observed DMA transfer errors. */
    uint32_t ServiceGaps;     /* Calls separated by more than our service limit. */

    uint32_t LastPvtMs;       /* STM32 processing time of latest accepted PVT. */
    uint32_t LastByteMs;      /* STM32 processing time of latest parsed byte. */

    uint8_t HasPvt;           /* A usable packet has arrived since reset/discard. */
    uint8_t Fresh;            /* Latest accepted packet is recent enough. */
    uint8_t PositionValid;    /* Fresh packet contains an acceptable position fix. */
    uint8_t UtcValid;         /* Fresh packet reports valid, resolved UTC. */
    uint8_t InitOK;           /* Hardware initialization completed. */

} NEO_M8_Stats_t;

extern volatile NEO_M8_Stats_t NEO_M8_Stats;
extern volatile UBX_NAV_PVT_t NEO_M8_PVT;

/* Optional DriveShield bench control packets. Register after Init, only on the
 * simulator link. The handler runs synchronously in the main-loop parser. */
void NEO_M8_SetCommandHandler(void (*handler)(uint8_t command));

#ifndef NEO_M8_HOST_TEST

extern volatile uint8_t rx_buffer[NEO_M8_RX_SIZE];

//Functions
/**
 * @brief 
 * Initialize GPS reception.
 * @param uart USART3 for the GPS module, or USART2 already configured for 115200 8N1.
 * @param uart_clock_hz actual USART peripheral clock frequency.
 * Returns 1 on successful initialization, otherwise 0.
 */
uint8_t NEO_M8_Init(USART_TypeDef* uart, uint32_t uart_clock_hz);

/**
 * @brief 
 *  Process bytes already received by DMA.
 * @param now_ms current millisecond timestamp from the application.
 * @return uint8_t 
 *  Returns 1 if this call accepted at least one NAV-PVT packet.
 *  Returns 0 otherwise
 */
uint8_t NEO_M8_Process(uint32_t now_ms);

#else
void NEO_M8_TestReset(void);
void NEO_M8_TestFeed(uint8_t byte, uint32_t now_ms);
void NEO_M8_TestFreshness(uint32_t now_ms);


#endif 
#endif /* NEO_M8_UBX_H */