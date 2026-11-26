#include "stm32g0b1xx.h"
#include "clock.h"
#include "gpio.h"
#include "sd_spi.h"
#include "system_time.h"
#include "archive_port.h"
#include "archive_store.h"
#include <stdio.h>
#include <string.h>

static AS_Store archiveStore;
static OutgoingRecord_t testRecord;
static uint32_t testSequence;
static uint64_t reportedSaved,reportedCheckpoints;
static uint8_t reportedReady,reportedFault,reportedLease;
static const uint8_t expectedId[16]={0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
                                    0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
/* Send short messages only while no asynchronous SD operation is in progress. */
static void Print(const char *text){UART_TxStr(USART2,text);}
/* Construct an identifiable synthetic telemetry record for storage-only tests.
 * Sequence is initialized from the recovered record count, not a production ID.
 * Batch 4 will use the real persistent boot identity and acquisition queue. */
static void MakeRecord(uint32_t now)
{
    memset(&testRecord,0,sizeof(testRecord));
    testRecord.Type=RECORD_TYPE_TELEMETRY;
    testRecord.Identity.Installation[0]=0x54455354U;testRecord.Identity.Boot=1;
    testRecord.QueueSequence=testSequence+1;testRecord.EnqueuedMs=now;
    TelemetryRecord_t *t=&testRecord.Payload.Telemetry;
    t->Sequence=testSequence+1;t->CapturedMs=now;t->EngineRPM=3200;
    t->SpeedKmh=85;t->CoolantTempC=-20;t->LatitudeE7=535461000;
    t->LongitudeE7=-1134938000;t->PositionValid=1;t->GpsAgeMs=10;
}
/* Report genuine engine state. Counts are small in this standalone test, so the
 * UART uses 32-bit formatting; the production engine retains 64-bit counters. */
static void Status(void)
{
    char line[280];const AS_Debug *d=&archiveStore.Debug;
    snprintf(line,sizeof(line),
      "Ready=%lu State=%u Fault=%u Full=%lu Recovered=%lu Pending=%lu Saved=%lu\r\n"
      "Acked=%lu Dirty=%lu Checkpoints=%lu BadSectors=%lu BadCheckpoints=%lu\r\n",
      (unsigned long)d->Ready,(unsigned)d->State,(unsigned)d->Fault,(unsigned long)d->Full,
      (unsigned long)d->RecoveredRecords,(unsigned long)d->PendingRecords,
      (unsigned long)d->SavedRecords,(unsigned long)d->AcknowledgedRecords,
      (unsigned long)d->CheckpointDirty,(unsigned long)d->Checkpoints,
      (unsigned long)d->BadSectors,(unsigned long)d->BadCheckpoints);
    Print(line);
}
/* Boot performs read-only FatFs validation. Runtime is the cooperative raw SD FSM. */
int main(void)
{
    Clock_InitPll(PLL_64MHZ);
    if(SysTick_Config(SystemCoreClock/1000U)!=0U)while(1){}
    RCC->IOPENR|=RCC_IOPENR_GPIOAEN;RCC->APBENR1|=RCC_APBENR1_USART2EN;
    GPIO_InitAlternateF(GPIOA,2,1);GPIO_InitAlternateF(GPIOA,3,1);
    UART_Init(USART2,115200,0);
    Print("\r\n--- DriveShield Archive Storage / Recovery Test ---\r\n");
    SD_SPI_Hardware_Init();AS_Config config;
    if(!AP_Prepare(expectedId,2,&config)) {
        char msg[140];snprintf(msg,sizeof(msg),"PREPARE FAILED: fault=%u FatFs=%lu file=%lu\r\n",
          (unsigned)archivePortDebug.Fault,(unsigned long)archivePortDebug.FatFsResult,
          (unsigned long)archivePortDebug.File);Print(msg);while(1){}
    }
    Print("Extents verified. Scanning archive; keep MCU running...\r\n");
    AS_Init(&archiveStore,&config);
    uint8_t command=0;
    while(1) {
        AS_Poll(&archiveStore,SystemTime_GetMs());
        /* Queue one terminal command, but do not print while SD is BUSY. */
        if(USART2->ISR&USART_ISR_RXNE_RXFNE) {
            uint8_t ch=(uint8_t)USART2->RDR;
            if(!command&&ch!='\r'&&ch!='\n')command=ch;
        }
        if(USART2->ISR&USART_ISR_ORE)USART2->ICR=USART_ICR_ORECF;
        if(archiveStore.Debug.State!=AS_IDLE&&archiveStore.Debug.State!=AS_FAILED)continue;
        if(archiveStore.Debug.Fault&&!reportedFault){reportedFault=1;Status();}
        if(archiveStore.Debug.Ready&&!reportedReady) {
            reportedReady=1;testSequence=(uint32_t)archiveStore.Debug.RecoveredRecords;
            Print("READY. a=append, p=peek, k=SIMULATE ACK, c=checkpoint, s=status\r\n");Status();
        }
        if(archiveStore.Debug.SavedRecords!=reportedSaved) {
            reportedSaved=archiveStore.Debug.SavedRecords;Print("APPEND VERIFIED\r\n");Status();
        }
        if(archiveStore.Debug.Checkpoints!=reportedCheckpoints) {
            reportedCheckpoints=archiveStore.Debug.Checkpoints;Print("CHECKPOINT VERIFIED\r\n");Status();
        }
        const OutgoingRecord_t *pending=AS_Pending(&archiveStore);
        if(pending&&!reportedLease) {
            char msg[160];reportedLease=1;
            snprintf(msg,sizeof(msg),"READ VERIFIED: queue_seq=%lu rpm=%lu coolant=%d lon_e7=%ld\r\n",
              (unsigned long)pending->QueueSequence,(unsigned long)pending->Payload.Telemetry.EngineRPM,
              (int)pending->Payload.Telemetry.CoolantTempC,(long)pending->Payload.Telemetry.LongitudeE7);Print(msg);
        }
        if(command) {
            uint8_t ch=command;command=0;
            if(ch=='s')Status();
            else if(ch=='a') {
                MakeRecord(SystemTime_GetMs());
                if(AS_Append(&archiveStore,&testRecord,1))++testSequence;
                else Print("APPEND NOT ACCEPTED (full, fault, or busy)\r\n");
            } else if(ch=='p') {
                if(pending)Print("Current record still leased; ACK or retry it\r\n");
                else if(!AS_RequestPending(&archiveStore))Print("No pending record (or fault)\r\n");
            } else if(ch=='k') {
                if(pending&&AS_Acknowledge(&archiveStore,&pending->Identity,pending->QueueSequence)) {
                    reportedLease=0;Print("SIMULATED ACK: RAM progress only; c saves checkpoint\r\n");Status();
                } else Print("No leased record to acknowledge\r\n");
            } else if(ch=='c') {
                if(!AS_RequestCheckpoint(&archiveStore))Print("No dirty progress (or fault)\r\n");
            }
        }
    }
}
