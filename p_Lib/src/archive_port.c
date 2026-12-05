#include "archive_port.h"
#include "ff.h"
#include "spi.h"
#include <stdio.h>
#include <string.h>
#if FF_DEFINED != 80386 || FF_MIN_SS != 512 || FF_MAX_SS != 512 || FF_FS_TINY != 0 || FF_LBA64 != 0 || FF_FS_EXFAT != 0
#error Requires supplied FatFs R0.16, 512-byte sectors, non-tiny, LBA32, no exFAT.
#endif
volatile AP_Debug archivePortDebug;
static uint32_t bases[AS_MAX_SEGMENTS+1],sizes[AS_MAX_SEGMENTS+1],fileCount;
static uint8_t attempted;
/* Preserve the first failure; cleanup errors are recorded separately. */
static void Fail(AP_Fault fault)
{if(archivePortDebug.Fault==AP_NONE)archivePortDebug.Fault=fault;archivePortDebug.Ready=0;}
/* Raw access is restricted to validated file data extents, never FAT/descriptor sectors. */
static int Transfer(void *context,uint32_t file,uint32_t sector,uint8_t *buffer,
                    uint8_t writing,uint32_t nowMs)
{
    (void)context;
    if(!archivePortDebug.Ready)return -1;
    if(file>=fileCount||!sector||sector>=sizes[file]||!buffer||writing>1)
    {Fail(AP_ARGUMENT);return -1;}
    SD_IOResult_t result=SD_AsyncBlock(bases[file]+sector,buffer,writing,nowMs);
    if(result==SD_IO_ERROR)Fail(AP_IO);
    else if(result==SD_IO_OK){if(writing)++archivePortDebug.Writes;else ++archivePortDebug.Reads;}
    return (int)result;
}
/* Read one byte to force FatFs R0.16 FIL.sect to identify its physical sector.
 * Full-sector reads may bypass FIL.sect, so they cannot be used for this mapping. */
static int Locate(FIL *file,uint32_t offset,uint32_t *lba)
{
    uint8_t byte;UINT got=0;
    FRESULT result=f_lseek(file,(FSIZE_t)offset*512U);
    if(result==FR_OK)result=f_read(file,&byte,1,&got);
    archivePortDebug.FatFsResult=result;
    if(result!=FR_OK){Fail(AP_FATFS);return 0;}
    if(got!=1){Fail(AP_LAYOUT);return 0;}
    *lba=(uint32_t)file->sect;return 1;
}
/* Verify every cluster transition plus the final sector. Within a FAT cluster,
 * sectors are consecutive. This uses O(number of segments) RAM, not an LBA table. */
static int Extent(FATFS *fs,FIL *file,uint32_t which)
{
    uint32_t base,last;
    if(!fs->csize||fs->n_fatent<2){Fail(AP_LAYOUT);return 0;}
    if(!Locate(file,0,&base))return 0;
    uint64_t end=(uint64_t)base+sizes[which];
    uint64_t volumeEnd=(uint64_t)fs->database+(uint64_t)(fs->n_fatent-2U)*fs->csize;
    if(base<fs->database||end>volumeEnd||end>UINT64_C(0x100000000))
    {Fail(AP_LAYOUT);return 0;}
    for(uint32_t offset=fs->csize;offset<sizes[which];offset+=fs->csize) {
        if(!Locate(file,offset,&last))return 0;
        ++archivePortDebug.ClusterChecks;
        if(last!=(uint64_t)base+offset){Fail(AP_FRAGMENTED);return 0;}
    }
    if(!Locate(file,sizes[which]-1,&last))return 0;
    if(last!=end-1){Fail(AP_FRAGMENTED);return 0;}
    for(uint32_t i=0;i<which;++i)
        if((uint64_t)base<(uint64_t)bases[i]+sizes[i]&&(uint64_t)bases[i]<end)
        {Fail(AP_OVERLAP);return 0;}
    bases[which]=base;return 1;
}
/* Open only pre-provisioned files read-only, validate all extents and unmount
 * before runtime raw-sector I/O. Do not mount FatFs again while this port is active. */
int AP_Prepare(const uint8_t expectedId[16],uint32_t segments,AS_Config *out)
{
    static FATFS fs;static FIL file;static uint8_t header[512];
    AS_Config cfg={0};uint8_t opened=0;UINT got=0;FRESULT result;
    if(attempted||!out||!expectedId||!segments||segments>AS_MAX_SEGMENTS)
    {Fail(AP_ARGUMENT);return 0;}
    attempted=1;cfg.Count=segments;memcpy(cfg.ArchiveId,expectedId,16);
    result=f_mount(&fs,"",1);
    archivePortDebug.FatFsResult=result;
    if(result!=FR_OK){Fail(AP_FATFS);goto cleanup;}
    if(fs.fs_type!=FS_FAT16&&fs.fs_type!=FS_FAT32){Fail(AP_LAYOUT);goto cleanup;}
    for(uint32_t i=0;i<=segments;++i) {
        char name[40];archivePortDebug.File=i;
        if(i==segments)snprintf(name,sizeof(name),"DSARCH/ACKS.BIN");
        else snprintf(name,sizeof(name),"DSARCH/SEG%05lu.BIN",(unsigned long)i);
        result=f_open(&file,name,FA_READ);archivePortDebug.FatFsResult=result;
        if(result!=FR_OK){Fail(AP_FATFS);goto cleanup;}opened=1;
        if(f_size(&file)<1024U||f_size(&file)%512U||f_size(&file)>128U*1024U*1024U)
        {Fail(AP_LAYOUT);goto cleanup;}
        sizes[i]=(uint32_t)(f_size(&file)/512U);
        result=f_read(&file,header,512,&got);archivePortDebug.FatFsResult=result;
        if(result!=FR_OK){Fail(AP_FATFS);goto cleanup;}
        if(got!=512){Fail(AP_LAYOUT);goto cleanup;}
        if(i==segments) {
            if(sizes[i]!=AJ_FILE_SECTORS||!AJ_CheckHeader(header,expectedId))
            {Fail(AP_LAYOUT);goto cleanup;}
        } else {
            cfg.Capacity[i]=sizes[i];cfg.Generation[i]=AJ_Get(header+32,8);
            if(!DSA_CheckSegment(header,expectedId,i,cfg.Generation[i],sizes[i]))
            {Fail(AP_LAYOUT);goto cleanup;}
        }
        if(!Extent(&fs,&file,i))goto cleanup;
        result=f_close(&file);opened=0;archivePortDebug.FatFsResult=result;
        if(result!=FR_OK){Fail(AP_FATFS);goto cleanup;}
    }
cleanup:
    if(opened){result=f_close(&file);archivePortDebug.CleanupResult=result;if(result!=FR_OK)Fail(AP_FATFS);}
    result=f_mount(NULL,"",0);
    if(result!=FR_OK){archivePortDebug.CleanupResult=result;Fail(AP_FATFS);}
    if(spiDebug.Fault!=SPI_FAULT_NONE)Fail(AP_IO);
    if(archivePortDebug.Fault!=AP_NONE)return 0;
    fileCount=segments+1;cfg.Transfer=Transfer;*out=cfg;archivePortDebug.Ready=1;return 1;
}
