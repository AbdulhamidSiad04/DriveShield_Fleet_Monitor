#include "archive_store.h"
#include <string.h>

/* Latch a failure; never restart an uncertain write automatically. */
static void Fail(AS_Store *s,AS_Fault fault)
{ s->Debug.Fault=fault;s->Debug.State=AS_FAILED;s->Debug.Ready=0; }
/* Unused sectors are all zero; any nonzero invalid sector is consumed, never reused. */
static int Blank(const uint8_t *p)
{ for(unsigned i=0;i<512;++i)if(p[i])return 0;return 1; }
/* Move a position to the next file if the current segment has ended. */
static void Normalize(const AS_Store *s,uint32_t *file,uint32_t *sector)
{
    while(*file<s->Config.Count && *sector>=s->Config.Capacity[*file]) {++*file;*sector=1;}
}
/* Build a content-bound position for one validated sector frame. */
static AJ_Cursor Position(const AS_Store *s,uint32_t file,uint32_t sector,uint16_t record)
{
    size_t pos=32;
    for(uint16_t i=0;i<record;++i)pos+=(size_t)AJ_Get(s->Buffer+pos,2);
    AJ_Cursor c={0};c.Segment=file;c.Sector=sector;c.Record=record;
    c.Generation=s->Config.Generation[file];
    c.FrameCrc=DSA_Crc32(s->Buffer+pos,(size_t)AJ_Get(s->Buffer+pos,2));return c;
}
/* Update dirty state without clearing a newer ACK received during checkpoint I/O. */
static void Dirty(AS_Store *s)
{ s->Debug.CheckpointDirty=(uint32_t)(AJ_Compare(&s->Ack,&s->Durable.Ack)!=0); }
/* Validate the fixed configuration; runtime RAM is independent of file capacity. */
void AS_Init(AS_Store *s,const AS_Config *config)
{
    memset(s,0,sizeof(*s));
    if(!config||!config->Transfer||!config->Count||config->Count>AS_MAX_SEGMENTS)
    {Fail(s,AS_BAD_CONFIG);return;}
    s->Config=*config;
    for(uint32_t i=0;i<config->Count;++i)
        if(config->Capacity[i]<2||!config->Generation[i]){Fail(s,AS_BAD_CONFIG);return;}
    s->Debug.State=AS_BOOT_JOURNAL;s->WriteSector=1;s->Sector=1;
}
/* Accept records only when no I/O is active. The upload lease has its own storage. */
int AS_Append(AS_Store *s,const OutgoingRecord_t *records,uint16_t count)
{
    if(!s->Debug.Ready||s->Debug.State!=AS_IDLE||s->Debug.Full||!records||!count||count>6)return 0;
    DSA_Begin(s->Buffer,s->WriteFile,s->Config.Generation[s->WriteFile],s->WriteSector);
    for(uint16_t i=0;i<count;++i)if(!DSA_Add(s->Buffer,records+i))return 0;
    if(!DSA_Seal(s->Buffer))return 0;
    s->AppendCount=count;s->Debug.State=AS_APPEND_WRITE;return 1;
}
/* Begin a read from the first unacknowledged physical position. */
int AS_RequestPending(AS_Store *s)
{
    if(!s->Debug.Ready||s->Debug.State!=AS_IDLE||s->Leased||!s->Debug.PendingRecords)return 0;
    s->File=s->Next.Segment;s->Sector=s->Next.Sector;
    Normalize(s,&s->File,&s->Sector);
    if(s->File>=s->Config.Count){Fail(s,AS_RUNTIME_CORRUPTION);return 0;}
    s->Debug.State=AS_PEEK_READ;return 1;
}
/* The pointer remains valid until acknowledged, including while appending to SD. */
const OutgoingRecord_t *AS_Pending(const AS_Store *s)
{ return s->Leased?&s->PendingRecord:NULL; }
/* Accept only the currently leased record's exact identity; duplicates return zero. */
int AS_Acknowledge(AS_Store *s,const BootIdentity_t *identity,uint32_t sequence)
{
    if(!s->Debug.Ready||!s->Leased||!identity||sequence!=s->PendingRecord.QueueSequence||
       identity->Boot!=s->PendingRecord.Identity.Boot||
       memcmp(identity->Installation,s->PendingRecord.Identity.Installation,16))return 0;
    s->Ack=s->Lease;s->Next=s->Lease;++s->Next.Record;
    s->Leased=0;--s->Debug.PendingRecords;++s->Debug.AcknowledgedRecords;Dirty(s);return 1;
}
/* Snapshot RAM progress; a stale durable checkpoint causes safe duplicate replay. */
int AS_RequestCheckpoint(AS_Store *s)
{
    if(!s->Debug.Ready||s->Debug.State!=AS_IDLE||!s->Debug.CheckpointDirty)return 0;
    if(s->Durable.Serial==UINT64_MAX){Fail(s,AS_SERIAL_EXHAUSTED);return 0;}
    s->Snapshot.Serial=s->Durable.Serial+1;s->Snapshot.Ack=s->Ack;
    s->JournalSlot=(uint32_t)((s->Snapshot.Serial-1)%AJ_SLOTS);
    AJ_Encode(s->Buffer,s->Config.ArchiveId,&s->Snapshot);
    s->Debug.State=AS_CHECKPOINT_WRITE;return 1;
}
/* Recovery counts only CRC-valid frames and validates the exact checkpoint target.
 * Invalid sectors are reported and reserved; later valid sectors remain visible. */
static void Scan(AS_Store *s)
{
    if(!Blank(s->Buffer)) {
        s->WriteFile=s->File;s->WriteSector=s->Sector+1;
        Normalize(s,&s->WriteFile,&s->WriteSector);
        if(!DSA_CheckData(s->Buffer,s->File,s->Config.Generation[s->File],s->Sector))
            {
            if(s->Debug.BadSectors>=32){Fail(s,AS_TOO_DAMAGED);return;}
            s->BadFile[s->Debug.BadSectors]=s->File;
            s->BadSector[s->Debug.BadSectors]=s->Sector;++s->Debug.BadSectors;
        }
        else {
            uint16_t count=(uint16_t)AJ_Get(s->Buffer+6,2);
            for(uint16_t i=0;i<count;++i) {
                AJ_Cursor c=Position(s,s->File,s->Sector,i);
                ++s->Debug.RecoveredRecords;
                int comparison=AJ_Compare(&c,&s->Ack);
                if(comparison==0) {
                    if(c.Generation!=s->Ack.Generation||c.FrameCrc!=s->Ack.FrameCrc)
                    {Fail(s,AS_BAD_CHECKPOINT);return;}
                    s->AckFound=1;
                }
                if(comparison>0) {
                    if(!s->Debug.PendingRecords)s->Next=c;
                    ++s->Debug.PendingRecords;
                }
            }
        }
    }
    ++s->Debug.ScannedSectors;++s->Sector;Normalize(s,&s->File,&s->Sector);
    if(s->File==s->Config.Count) {
        if(s->Ack.Sector&&!s->AckFound){Fail(s,AS_BAD_CHECKPOINT);return;}
        s->Debug.Full=s->WriteFile==s->Config.Count;
        s->Debug.Ready=1;s->Debug.State=AS_IDLE;
    }
}
/* Every call advances at most one asynchronous sector request; there are no
 * waits for MQTT, filesystem operations or busy-delay loops in this engine. */
void AS_Poll(AS_Store *s,uint32_t nowMs)
{
    AS_State state=s->Debug.State;
    if(state==AS_IDLE||state==AS_FAILED)return;
    uint32_t file=s->File,sector=s->Sector;uint8_t writing=0;
    uint8_t *buffer=s->Buffer;
    if(state==AS_BOOT_JOURNAL) {file=s->Config.Count;sector=s->JournalSlot+1;}
    else if(state==AS_APPEND_WRITE||state==AS_APPEND_VERIFY) {
        file=s->WriteFile;sector=s->WriteSector;
        writing=state==AS_APPEND_WRITE;if(!writing)buffer=s->Verify;
    } else if(state==AS_CHECKPOINT_WRITE||state==AS_CHECKPOINT_VERIFY) {
        file=s->Config.Count;sector=s->JournalSlot+1;
        writing=state==AS_CHECKPOINT_WRITE;if(!writing)buffer=s->Verify;
    }
    int result=s->Config.Transfer(s->Config.Context,file,sector,buffer,writing,nowMs);
    if(result==0)return;
    if(result!=1){Fail(s,AS_IO_ERROR);return;}
    switch(state) {
    case AS_BOOT_JOURNAL: {
        AJ_Entry candidate;
        if(AJ_Decode(s->Buffer,s->Config.ArchiveId,s->JournalSlot,&candidate)) {
            if(candidate.Serial>s->Durable.Serial)s->Durable=candidate;
        } else if(!Blank(s->Buffer))++s->Debug.BadCheckpoints;
        if(++s->JournalSlot==AJ_SLOTS) {
            s->Ack=s->Durable.Ack;
            if(s->Ack.Sector&&(s->Ack.Segment>=s->Config.Count||
               s->Ack.Sector>=s->Config.Capacity[s->Ack.Segment]||
               s->Ack.Generation!=s->Config.Generation[s->Ack.Segment]))
            {Fail(s,AS_BAD_CHECKPOINT);break;}
            s->File=0;s->Sector=1;s->Debug.State=AS_BOOT_SCAN;
        }break;
    }
    case AS_BOOT_SCAN:Scan(s);break;
    case AS_APPEND_WRITE:s->Debug.State=AS_APPEND_VERIFY;break;
    case AS_APPEND_VERIFY:
        if(memcmp(s->Buffer,s->Verify,512)){Fail(s,AS_VERIFY_ERROR);break;}
        if(!s->Debug.PendingRecords) {
            memset(&s->Next,0,sizeof(s->Next));s->Next.Segment=s->WriteFile;
            s->Next.Sector=s->WriteSector;s->Next.Generation=s->Config.Generation[s->WriteFile];
        }
        s->Debug.PendingRecords+=s->AppendCount;s->Debug.SavedRecords+=s->AppendCount;
        ++s->WriteSector;Normalize(s,&s->WriteFile,&s->WriteSector);
        s->Debug.Full=s->WriteFile==s->Config.Count;s->Debug.State=AS_IDLE;break;
    case AS_PEEK_READ: {
        int valid=DSA_CheckData(s->Buffer,s->File,s->Config.Generation[s->File],s->Sector);
        uint16_t first=(s->File==s->Next.Segment&&s->Sector==s->Next.Sector)?s->Next.Record:0;
        if(valid&&first<AJ_Get(s->Buffer+6,2)) {
            s->Lease=Position(s,s->File,s->Sector,first);
            if(!DSA_Get(s->Buffer,first,&s->PendingRecord)){Fail(s,AS_RUNTIME_CORRUPTION);break;}
            s->Leased=1;s->Debug.State=AS_IDLE;break;
        }
        /* Skip only damage explicitly quarantined at boot. A newly damaged or
         * unexpectedly blank sector stops delivery before a later ACK can pass it. */
        if(!valid) {
            int known=0;
            for(uint32_t i=0;i<s->Debug.BadSectors;++i)
                if(s->BadFile[i]==s->File&&s->BadSector[i]==s->Sector)known=1;
            if(!known){Fail(s,AS_RUNTIME_CORRUPTION);break;}
        }
        ++s->Sector;Normalize(s,&s->File,&s->Sector);
        if(s->File==s->Config.Count)Fail(s,AS_RUNTIME_CORRUPTION);
        break;
    }
    case AS_CHECKPOINT_WRITE:s->Debug.State=AS_CHECKPOINT_VERIFY;break;
    case AS_CHECKPOINT_VERIFY:
        if(memcmp(s->Buffer,s->Verify,512)){Fail(s,AS_VERIFY_ERROR);break;}
        s->Durable=s->Snapshot;++s->Debug.Checkpoints;Dirty(s);s->Debug.State=AS_IDLE;break;
    default:Fail(s,AS_BAD_CONFIG);break;
    }
}
