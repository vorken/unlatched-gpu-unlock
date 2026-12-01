// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
/* No GPU access here. Spend/readback must finish before GuRootPrepare. */
#include "auto_policy.h"
static EFI_RUNTIME_SERVICES *Rt;
static UA_BANK Bank,Guard;
static UA_RECEIPT Receipt;
static BOOLEAN Eligible,Spent,GuardUnsafe;
static CHAR16 RunName[18];
static CHAR16 PolicyName[]=L"GuUr4Policy",GuardName[]=L"GuUr4BootGuard",ReceiptName[]=L"GuUr4Receipt";
static EFI_STATUS ReadBank(CHAR16 *name,UINT32 wanted,UA_BANK *b){
 UINT32 attr=0;UINTN n=96;EFI_STATUS s=Rt->GetVariable(name,&UaVendor,&attr,&n,b);
 if(s!=EFI_SUCCESS)return s;return attr==wanted && n==96?EFI_SUCCESS:EFI_COMPROMISED_DATA;
}
static EFI_STATUS WriteExact(CHAR16 *name,UINT32 attrs,VOID *data,UINTN size){
 UINT8 check[sizeof(UA_RECEIPT)];if(size>sizeof(check))return EFI_INVALID_PARAMETER;
 EFI_STATUS s=Rt->SetVariable(name,&UaVendor,attrs,size,data);if(s!=EFI_SUCCESS)return s;
 UINT32 a=0;UINTN n=sizeof(check);s=Rt->GetVariable(name,&UaVendor,&a,&n,check);
 if(s!=EFI_SUCCESS)return s;return a==attrs && n==size && !memcmp(data,check,size)?EFI_SUCCESS:EFI_COMPROMISED_DATA;
}
static EFI_STATUS Record(UINT32 phase,EFI_STATUS status){
 Receipt.phase=phase;Receipt.status=status;Receipt.crc32=0;Receipt.crc32=UaCrc(&Receipt,sizeof(Receipt));
 return WriteExact(ReceiptName,UA_NV_ATTR,&Receipt,sizeof(Receipt));
}
EFI_STATUS UaOpen(EFI_SYSTEM_TABLE *table,const UA_OPTIONS *options){
 Eligible=Spent=GuardUnsafe=FALSE;memset(&Bank,0,96);memset(&Receipt,0,sizeof(Receipt));
 Rt=table->RuntimeServices;
 if(!Rt || !Rt->GetVariable || !Rt->SetVariable || !Rt->GetTime)return EFI_UNSUPPORTED;
 if(!options || options->magic!=UA_OPTIONS_MAGIC || options->version!=1 || options->size!=24 || !UaNonzeroGuid(&options->session))return EFI_ACCESS_DENIED;
 Guard=(UA_BANK){.magic=UA_BANK_MAGIC,.version=1,.size=96,.session=options->session,.outcome=UA_DENIED,.engine=-1};
 UA_BANK previous;EFI_STATUS found=ReadBank(GuardName,UA_VOL_ATTR,&previous);
 /* ANY existing guard refuses a second entry. Invalidate its success proof
  * before returning to Windows; retained warm-reset guards also fail safely. */
 UaBankSeal(&Guard);EFI_STATUS s=WriteExact(GuardName,UA_VOL_ATTR,&Guard,96);
 if(s!=EFI_SUCCESS){GuardUnsafe=TRUE;return s;}
 if(found!=EFI_NOT_FOUND)return EFI_ALREADY_STARTED;
 s=ReadBank(PolicyName,UA_NV_ATTR,&Bank);
 if(s!=EFI_SUCCESS || !UaBankValid(&Bank) || memcmp(&Bank.session,&options->session,16))return EFI_ACCESS_DENIED;
 UA_BANK next;if(!UaNext(&Bank,&next))return EFI_ACCESS_DENIED;
 Receipt=(UA_RECEIPT){.magic=UA_RECEIPT_MAGIC,.version=1,.size=sizeof(Receipt),.session=Bank.session,
  .epoch=Bank.epoch,.attempt=next.attempt,.source=UaSource,.target=UaWindows,.engine=-1};
 s=Rt->GetTime(&Receipt.time,NULL);if(s!=EFI_SUCCESS)return s;
 s=Record(1,EFI_SUCCESS);if(s!=EFI_SUCCESS)return s;
 /* Enrollment GUID and epoch make the diagnostic run name unique across
  * re-enrollment. A collision refuses; it never reopens/overwrites a log. */
 UINT64 key=next.attempt;const UINT8 *id=(const UINT8 *)&Bank.session;
 for(UINTN i=0;i<16;i++)key=(key<<5)^(key>>59)^id[i];
 RunName[0]=L'R';for(UINTN i=0;i<16;i++)RunName[i+1]=L"0123456789abcdef"[(key>>((15-i)*4))&15];RunName[17]=0;
 Eligible=TRUE;return EFI_SUCCESS;
}
EFI_STATUS UaConsume(VOID){
 if(!Eligible || Spent || GuardUnsafe)return EFI_ACCESS_DENIED;
 UA_BANK fresh,next;
 EFI_STATUS s=ReadBank(PolicyName,UA_NV_ATTR,&fresh);
 if(s!=EFI_SUCCESS || memcmp(&fresh,&Bank,96) || !UaNext(&Bank,&next))return EFI_ACCESS_DENIED;
 /* Nonvolatile spend is acknowledged and read back BEFORE maps, grants,
  * MSE/BME or any engine write. A failed/ambiguous write runs no engine. */
 s=WriteExact(PolicyName,UA_NV_ATTR,&next,96);if(s!=EFI_SUCCESS)return s;
 Bank=next;Spent=TRUE;Eligible=FALSE;Guard=Bank;
 s=WriteExact(GuardName,UA_VOL_ATTR,&Guard,96);if(s!=EFI_SUCCESS){GuardUnsafe=TRUE;return s;}
 return Record(2,EFI_SUCCESS);
}
EFI_STATUS UaComplete(BOOLEAN success,INT32 engine,UINT32 flags,UINT32 flrs,BOOLEAN clean,UINTN bytes,const UINT8 *digest){
 if(!Spent)return EFI_ACCESS_DENIED;
 UA_BANK next;if(!UaFinishBank(&Bank,&next,success,engine,flags))return EFI_COMPROMISED_DATA;
 EFI_STATUS s=WriteExact(PolicyName,UA_NV_ATTR,&next,96);
 if(s!=EFI_SUCCESS){GuardUnsafe=TRUE;return s;}
 Bank=next;Guard=next;s=WriteExact(GuardName,UA_VOL_ATTR,&Guard,96);
 if(s!=EFI_SUCCESS){GuardUnsafe=TRUE;return s;}
 Receipt.flags=flags;Receipt.engine=engine;Receipt.flrs=flrs;Receipt.maps=49;Receipt.max_pages=511;Receipt.cleanup=clean;
 Receipt.log_bytes=bytes;if(digest)memcpy(Receipt.log_digest,digest,32);
 return Record(3,success?EFI_SUCCESS:EFI_DEVICE_ERROR);
}
EFI_STATUS UaHandoff(VOID){return Record(4,EFI_SUCCESS);}
EFI_STATUS UaDisarm(VOID){
 if(!UaBankValid(&Bank))return EFI_ACCESS_DENIED;
 /* A failed SetVariable may nevertheless have stored the next spend. Never
  * restore the cached old count while disabling after an ambiguous write. */
 UA_BANK off;EFI_STATUS read=ReadBank(PolicyName,UA_NV_ATTR,&off);
 if(read!=EFI_SUCCESS || !UaBankValid(&off) || memcmp(&off.session,&Bank.session,16) || off.epoch!=Bank.epoch || off.used<Bank.used || off.used>Bank.used+1)return EFI_COMPROMISED_DATA;
 off.enabled=0;UaBankSeal(&off);
 EFI_STATUS s=WriteExact(PolicyName,UA_NV_ATTR,&off,96);
 if(s!=EFI_SUCCESS){GuardUnsafe=TRUE;return s;}Bank=off;Eligible=FALSE;return EFI_SUCCESS;
}
VOID UaReturned(EFI_STATUS status){Record(5,status);}
const UA_BANK *UaCurrent(VOID){return &Bank;}
BOOLEAN UaEligible(VOID){return Eligible;}
BOOLEAN UaWasSpent(VOID){return Spent;}
BOOLEAN UaGuardUnsafe(VOID){return GuardUnsafe;}
const CHAR16 *UaRunName(VOID){return Eligible?RunName:NULL;}
