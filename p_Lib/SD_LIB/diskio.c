#include "ff.h"
#include "diskio.h"
#include "sd_spi.h"

//static variable to track the initialization status of the physical drive

static DSTATUS Stat = STA_NOINIT;


/*
FatFs calls this function whem f_mount() or f_open() is executed for the first time.
It is responsible for waking up the physical drive and preparing it for I/O operations.
We map this directly to our bare metal SD_Init() state machine to handle the CMD0/CMD8/ACMD41 boot sequence
*/
DSTATUS disk_initialize(BYTE pdrv)
{
  if(pdrv != 0) return STA_NOINIT;

  if(SD_Init())
  {
    Stat &= ~STA_NOINIT; // Clear the NOINIT flag upon successful hardware boot
  }
  else
  {
    Stat |= STA_NOINIT;
  }

  return Stat;
}

/*
FatFs calls this frequently to check if the drive is physically present, initialized, or write-protected
before attempting file operations. Since this prototype doesnt use a hardware card-detect pin, we simply return the cached initialization state.
*/
DSTATUS disk_status (BYTE pdrv) 
{
    if (pdrv != 0) return STA_NOINIT;
    return Stat;
}

/*
The core data extraction bridge. 
FatFs requests raw data by logical block address(LBA) and 
sector count. We translate this request by looping our hardware-level SD_ReadBlock() function,
sending CMD17 to pull 512 byte chunks from the flash memory into the provided RAM buffer.
*/
DRESULT disk_read (BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) 
{
    if (pdrv != 0 || count == 0) return RES_PARERR;
    if (Stat & STA_NOINIT) return RES_NOTRDY;
    
    // FatFs may request multiple continuous sectors. 
    // We loop our verified single-block read function for each 512-byte chunk.
    for (UINT i = 0; i < count; i++) {
        // SDHC/SDXC cards use block addressing natively, so `sector + i` maps perfectly.
        // `buff + (i * 512)` increments the pointer into the target RAM array.
        if (!SD_ReadBlock(sector + i, buff + (i * 512))) {
            return RES_ERROR;
        }
    }
    
    return RES_OK;
}

/*
The core data writing bridge
When the application calls f_printf() or f_sync(),
FatFs organizes the FAT32 tables in RAM and flushes them here.
We loop our SD_WriteBlock() to send CMD24 and physically burn those 512 bytes into the SD card's NAND flash
*/
DRESULT disk_write (BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) 
{
    if (pdrv != 0 || count == 0) return RES_PARERR;
    if (Stat & STA_NOINIT) return RES_NOTRDY;
    
    // Loop the single-block write function to handle multi-sector payloads
    for (UINT i = 0; i < count; i++) {
        if (!SD_WriteBlock(sector + i, buff + (i * 512))) {
            return RES_ERROR;
        }
    }
    
    return RES_OK;
}

/*
This handles low-level queries and commands from FatFs that don't 
involve transferring actual file data. It answers structural questions
i.e., What is your sector size? and executes synchronization commands
Enusuring all pending writes are physically finished.
*/
DRESULT disk_ioctl (BYTE pdrv, BYTE cmd, void* buff) 
{
    if (pdrv != 0) return RES_PARERR;
    if (Stat & STA_NOINIT) return RES_NOTRDY;
    
    switch (cmd) {
        case CTRL_SYNC:
            // Since the SD_WriteBlock function is entirely blocking and polls MISO
            // until the flash burn is complete, the drive is inherently synchronized 
            // when the function returns. No additional hardware flush is required.
            return RES_OK;
            
        case GET_SECTOR_SIZE:
            // Standard sector size for SDHC/SDXC cards
            *(WORD*)buff = 512;
            return RES_OK;
            
        case GET_BLOCK_SIZE:
            // Specifies the erase block size in units of sector size. 
            // Setting this to 1 is perfectly safe for standard FAT32 mounting.
            *(DWORD*)buff = 1;
            return RES_OK;
            
        default:
            return RES_PARERR;
    }
}


/*
FAT32 standard requires creation and modification timestamps for every file.
FatFs calls this automatically whenever a file is modified. 
Untill the STM32 RTC is configured, this dummy function returns a hardcoded timestamp
of January 1, 2026, 00:00:00 to satisfy the compiler and file system.
*/
DWORD get_fattime (void) 
{
    // FAT time format:
    // bit31:25 Year origin from the 1980 (0..127 e.g. 37 for 2017)
    // bit24:21 Month (1..12)
    // bit20:16 Day of the month (1..31)
    // bit15:11 Hour (0..23)
    // bit10:5  Minute (0..59)
    // bit4:0   Second / 2 (0..29 e.g. 14 for 28s)
    
    return ((DWORD)(2026 - 1980) << 25) | 
           ((DWORD)1 << 21) | 
           ((DWORD)1 << 16);
}