#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "sd_spi.h"
#include "system_time.h"
#include "backlog_port.h"
#include "ds_store.h"
#include "ds_store_sd.h"
#include <stdio.h>
#include <string.h>


#define STORE_TEST_MODE 4

#if STORE_TEST_MODE < 1 || STORE_TEST_MODE > 4
#error STORE_TEST_MODE must be 1, 2, 3 or 4.
#endif

/* Static allocation avoids putting the record buffers on the MCU stack. */
static DS_Store store;
static DS_Packet expected;

/** @brief Prints a terminal test result and leaves debugger state intact. */
static void Stop(const char *message)
{
    UART_TxStr(USART2, message);
    while (1)
    {
        // Standalone test completed or failed; do not issue another request.
    }
}

/**
 * @brief Builds an immutable test record to compare across separate boots.
 * It is never published to AWS. Fixed identity allows a byte-for-byte check
 * after reset without needing CAN/GPS modules or a saved RAM reference.
 */
static void BuildExpected(void)
{
    static const char key[] = "0123456789abcdef0123456789abcdef#1#1";
    static const char json[] =
        "{\"schema\":2,\"kind\":\"telemetry\","
        "\"installation_id\":\"0123456789abcdef0123456789abcdef\","
        "\"boot_id\":1,\"queue_seq\":1,\"rpm\":1200,\"speed_kmh\":45}";
    memset(&expected, 0, sizeof(expected));
    memcpy(expected.key, key, sizeof(key));
    memcpy(expected.json, json, sizeof(json));
    expected.kind = 0U;
    expected.length = (uint16_t)(sizeof(json) - 1U);
}

/** @brief Compares recovered identity, type, length and exact JSON bytes. */
static int MatchesExpected(void)
{
    return store.packet.kind == expected.kind &&
           store.packet.length == expected.length &&
           strcmp(store.packet.key, expected.key) == 0 &&
           memcmp(store.packet.json, expected.json, expected.length + 1U) == 0;
}

/**
 * @brief Runs one explicit persistence-test mode using cooperative storage I/O.
 * No FatFs log appends, MQTT traffic or sector-probe writes run during this test.
 */
int main(void)
{
    // Application phases: 0 scan, 1 save, 2 read, 3 checkpoint.
    uint8_t phase = 0U;
    char message[120];

    Clock_InitPll(PLL_64MHZ);
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN;
    GPIO_InitAlternateF(GPIOA, 2, 1);
    GPIO_InitAlternateF(GPIOA, 3, 1);
    UART_Init(USART2, 115200, 0);
    UART_TxStr(USART2, "\r\n--- DriveShield Record Persistence Test ---\r\n");

    // Reuse the production project's system_time module and SysTick_Handler.
    if (SysTick_Config(SystemCoreClock / 1000U) != 0U)
        Stop("FAIL: SysTick configuration\r\n");

    SD_SPI_Hardware_Init();
    if (!BacklogPort_Prepare("driveshield-001"))
        Stop("FAIL: backlog preparation; inspect backlogPortDebug\r\n");

    BuildExpected();
    if (!DS_PacketValid(&expected)) Stop("FAIL: test packet framing\r\n");

    snprintf(message, sizeof(message), "Mode %u. Scanning record slots...\r\n",
             (unsigned)STORE_TEST_MODE);
    UART_TxStr(USART2, message);
    DS_StoreMount(&store, DS_StoreSD_GetIO());

    while (1)
    {
        // Each update makes at most one block-I/O call and returns when BUSY.
        DS_StoreUpdate(&store);
        if (store.op != DS_STORE_IDLE) continue;
        if (store.result < 0)
            Stop("FAIL: storage operation; inspect dsStoreDebug/sdAsyncDebug\r\n");

        if (phase == 0U)
        {
            uint32_t pending = DS_StorePending(&store);
            snprintf(message, sizeof(message), "Pending records: %lu\r\n",
                     (unsigned long)pending);
            UART_TxStr(USART2, message);

            if (STORE_TEST_MODE == 4)
            {
                if (pending != 0U) Stop("FAIL: delivered record recovered as pending\r\n");
                Stop("PASS: delivered checkpoint survived restart; pending=0\r\n");
            }
            if (STORE_TEST_MODE == 1)
            {
                if (pending != 0U)
                    Stop("STOP: seed mode requires empty storage; use mode 2 to recover\r\n");
                if (!DS_StoreAppend(&store, &expected)) Stop("FAIL: append rejected\r\n");
                phase = 1U;
            }
            else
            {
                // Recovery never creates a replacement record if data is missing.
                if (pending != 1U) Stop("FAIL: expected one previously saved record\r\n");
                if (!DS_StoreReadOldest(&store)) Stop("FAIL: read rejected\r\n");
                phase = 2U;
            }
        }
        else if (phase == 1U)
        {
            UART_TxStr(USART2, "Record saved. Verifying original key and JSON...\r\n");
            if (!DS_StoreReadOldest(&store)) Stop("FAIL: readback rejected\r\n");
            phase = 2U;
        }
        else if (phase == 2U)
        {
            if (!MatchesExpected()) Stop("FAIL: saved record differs from original\r\n");
            if (STORE_TEST_MODE == 1)
                Stop("PASS: record saved and verified; pending=1. Next run mode 2.\r\n");
            if (STORE_TEST_MODE == 2)
                Stop("PASS: original record recovered after restart; pending=1\r\n");

            // Mode 3 deliberately exercises the checkpoint API in isolation.
            // Never transplant this unconditional call into the MQTT application.
            UART_TxStr(USART2, "Test-only delivered checkpoint...\r\n");
            if (!DS_StoreAck(&store, store.slot, store.activeGeneration))
                Stop("FAIL: checkpoint rejected\r\n");
            phase = 3U;
        }
        else
        {
            if (DS_StorePending(&store) != 0U) Stop("FAIL: checkpoint did not free slot\r\n");
            Stop("PASS: delivered checkpoint verified; pending=0. Next run mode 4.\r\n");
        }
    }
}
