#include "archive_journal.h"
#include "ds_archive_format.h"
#include <string.h>
/* Avoid unaligned integer accesses and CPU-dependent structure padding. */
uint64_t AJ_Get(const uint8_t *p, unsigned n)
{
    uint64_t v=0;
    for (unsigned i=0;i<n;++i) v|=(uint64_t)p[i]<<(8U*i);
    return v;
}
/* Emit a fixed-width little-endian integer. Callers use widths 2, 4 or 8. */
void AJ_Put(uint8_t *p,uint64_t v,unsigned n)
{
    for(unsigned i=0;i<n;++i) {p[i]=(uint8_t)v;v>>=8;}
}
/* The descriptor belongs to one provisioned archive UUID. */
void AJ_Header(uint8_t s[512],const uint8_t id[16])
{
    memset(s,0,512);memcpy(s,"DSJH",4);AJ_Put(s+4,1,2);AJ_Put(s+6,512,2);
    memcpy(s+8,id,16);AJ_Put(s+24,AJ_SLOTS,4);
    AJ_Put(s+508,DSA_Crc32(s,508),4);
}
/* Canonical comparison checks reserved bytes in addition to CRC. */
int AJ_CheckHeader(const uint8_t s[512],const uint8_t id[16])
{
    uint8_t expected[512];AJ_Header(expected,id);return !memcmp(s,expected,512);
}
/* Checkpoints alternate across 32 sectors; old entries remain recovery candidates. */
void AJ_Encode(uint8_t s[512],const uint8_t id[16],const AJ_Entry *e)
{
    memset(s,0,512);memcpy(s,"DSJC",4);AJ_Put(s+4,1,2);memcpy(s+8,id,16);
    AJ_Put(s+24,e->Serial,8);AJ_Put(s+32,e->Ack.Segment,4);
    AJ_Put(s+36,e->Ack.Sector,4);AJ_Put(s+40,e->Ack.Record,2);
    AJ_Put(s+44,e->Ack.FrameCrc,4);AJ_Put(s+48,e->Ack.Generation,8);
    AJ_Put(s+508,DSA_Crc32(s,508),4);
}
/* Decode only a complete, canonical entry in its expected rotation slot. */
int AJ_Decode(const uint8_t s[512],const uint8_t id[16],unsigned slot,AJ_Entry *e)
{
    if(memcmp(s,"DSJC",4)||AJ_Get(s+4,2)!=1||memcmp(s+8,id,16)||
       AJ_Get(s+508,4)!=DSA_Crc32(s,508))return 0;
    AJ_Entry x={0};x.Serial=AJ_Get(s+24,8);
    x.Ack.Segment=(uint32_t)AJ_Get(s+32,4);x.Ack.Sector=(uint32_t)AJ_Get(s+36,4);
    x.Ack.Record=(uint16_t)AJ_Get(s+40,2);x.Ack.FrameCrc=(uint32_t)AJ_Get(s+44,4);
    x.Ack.Generation=AJ_Get(s+48,8);
    if(!x.Serial||!x.Ack.Sector||!x.Ack.Generation||slot>=AJ_SLOTS||
       (x.Serial-1U)%AJ_SLOTS!=slot)return 0;
    uint8_t expected[512];AJ_Encode(expected,id,&x);
    if(memcmp(s,expected,512))return 0;
    *e=x;return 1;
}
/* Lexicographic position is stable even when a previous sector is unreadable. */
int AJ_Compare(const AJ_Cursor *a,const AJ_Cursor *b)
{
    if(!a->Sector||!b->Sector)return (!!a->Sector)-(!!b->Sector);
    if(a->Segment!=b->Segment)return a->Segment>b->Segment?1:-1;
    if(a->Sector!=b->Sector)return a->Sector>b->Sector?1:-1;
    return (a->Record>b->Record)-(a->Record<b->Record);
}
