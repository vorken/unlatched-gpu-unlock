// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
/* SPDX-License-Identifier: GPL-2.0-only
 * Packed ABI shared with Windows. */
#pragma once
#include <Uefi.h>
#include "runtime.h"
#define UA_BANK_MAGIC 0x34425547U
#define UA_RECEIPT_MAGIC 0x34525547U
#define UA_OPTIONS_MAGIC 0x344f5547U
#define UA_NV_ATTR 7U
#define UA_VOL_ATTR 6U
#define UA_MAX 7U
#define UA_FLAGS_SUCCESS 31U
#define UA_IDLE 0U
#define UA_INFLIGHT 1U
#define UA_SUCCESS 2U
#define UA_FAILED 3U
#define UA_ACKED 4U
#define UA_DENIED 5U
static EFI_GUID UaVendor={0xfc20f435,0x1582,0x49a2,{0x93,0xa5,0xf1,0xd7,0x54,0x08,0x37,0xf4}};
static const EFI_GUID UaSource={0x11111111,0x1111,0x4111,{0x81,0x11,0x11,0x11,0x11,0x11,0x11,0x11}};
static const EFI_GUID UaWindows={0x22222222,0x2222,0x4222,{0x82,0x22,0x22,0x22,0x22,0x22,0x22,0x22}};
#pragma pack(push,1)
typedef struct {UINT32 magic;UINT16 version,size;EFI_GUID session;} UA_OPTIONS;
typedef struct {
 UINT32 magic;UINT16 version,size;UINT32 enabled,max,used,outcome;
 UINT64 epoch;EFI_GUID session;UINT64 attempt;INT32 engine;UINT32 flags;
 UINT64 last_ack_boot,last_ack_attempt,reserved;UINT32 crc32,reserved2;
} UA_BANK;
typedef struct {
 UINT32 magic;UINT16 version,size;UINT32 phase,flags;EFI_GUID session;
 UINT64 epoch,attempt;EFI_GUID source,target;UINT64 status;INT32 engine;UINT32 flrs;
 UINT32 maps,max_pages,cleanup,reserved;UINT64 log_bytes;UINT8 log_digest[32];
 EFI_TIME time;UINT32 crc32,reserved2;
} UA_RECEIPT;
#pragma pack(pop)
_Static_assert(sizeof(UA_OPTIONS)==24,"option ABI");
_Static_assert(sizeof(UA_BANK)==96,"bank ABI");
_Static_assert(sizeof(UA_RECEIPT)==176,"receipt ABI");
static inline UINT32 UaCrc(const VOID *data,UINTN n){
 const UINT8 *p=data;UINT32 c=~0U;for(UINTN i=0;i<n;i++){c^=p[i];for(UINTN j=0;j<8;j++)c=(c>>1)^(0xedb88320U&-(c&1));}return ~c;
}
static inline VOID UaBankSeal(UA_BANK *b){b->crc32=0;b->crc32=UaCrc(b,sizeof(*b));}
static inline BOOLEAN UaNonzeroGuid(const EFI_GUID *g){static const EFI_GUID zero={0};return memcmp(g,&zero,16)!=0;}
static inline BOOLEAN UaBankValid(const UA_BANK *bank){
 UA_BANK b=*bank;UINT32 crc=b.crc32;b.crc32=0;
 if(b.magic!=UA_BANK_MAGIC || b.version!=1 || b.size!=96 || b.enabled>1 || b.max!=UA_MAX || b.used>UA_MAX ||
    !b.epoch || b.epoch>(~0ULL>>3) || !UaNonzeroGuid(&b.session) || b.reserved || b.reserved2 || UaCrc(&b,96)!=crc)return FALSE;
 if(b.outcome==UA_IDLE || b.outcome==UA_ACKED)return !b.used && !b.attempt && b.engine==-1 && !b.flags;
 if(b.outcome==UA_INFLIGHT)return b.used && b.attempt==(b.epoch<<3)+b.used && b.engine==-1 && !b.flags;
 if(b.outcome==UA_SUCCESS)return b.used && b.attempt==(b.epoch<<3)+b.used && b.engine==0 && b.flags==UA_FLAGS_SUCCESS;
 if(b.outcome==UA_FAILED)return !b.enabled && b.used && b.attempt==(b.epoch<<3)+b.used;
 return FALSE;
}
static inline BOOLEAN UaNext(const UA_BANK *old,UA_BANK *next){
 if(!UaBankValid(old) || !old->enabled || old->used>=UA_MAX || old->outcome==UA_FAILED)return FALSE;
 *next=*old;next->used++;next->attempt=(next->epoch<<3)+next->used;next->outcome=UA_INFLIGHT;next->engine=-1;next->flags=0;UaBankSeal(next);return TRUE;
}
static inline BOOLEAN UaFinishBank(const UA_BANK *old,UA_BANK *next,BOOLEAN success,INT32 engine,UINT32 flags){
 if(!UaBankValid(old) || old->outcome!=UA_INFLIGHT)return FALSE;
 *next=*old;next->engine=engine;next->flags=flags;next->outcome=success?UA_SUCCESS:UA_FAILED;
 if(success && (engine || flags!=UA_FLAGS_SUCCESS))return FALSE;
 if(!success)next->enabled=0;UaBankSeal(next);return UaBankValid(next);
}
static inline BOOLEAN UaAcknowledge(const UA_BANK *old,UA_BANK *next,UINT64 boot,UINT64 attempt){
 if(!UaBankValid(old) || !old->enabled || old->outcome!=UA_SUCCESS || old->attempt!=attempt || !boot ||
    boot<=old->last_ack_boot || old->epoch==(~0ULL>>3))return FALSE;
 *next=*old;next->epoch++;next->used=0;next->outcome=UA_ACKED;next->attempt=0;next->engine=-1;next->flags=0;
 next->last_ack_boot=boot;next->last_ack_attempt=attempt;UaBankSeal(next);return TRUE;
}
