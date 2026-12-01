// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
/* Real policy and variable I/O; all firmware services are models. */
#include <stdio.h>
#include <stdlib.h>
#include "../auto_policy.c"
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"policy line%d: %s\n",__LINE__,#x);exit(1);}}while(0)
static unsigned checks,policyWrites;
static UA_BANK Nv,Vol;static UA_RECEIPT Rec;
static BOOLEAN NvExists,VolExists,RecExists;
static unsigned Fault;static EFI_RUNTIME_SERVICES Runtime;static EFI_SYSTEM_TABLE Table;
static EFI_GUID Session={1,2,3,{4,5,6,7,8,9,10,11}};
static BOOLEAN Eq(CHAR16 *a,CHAR16 *b){for(UINTN i=0;i<64;i++){if(a[i]!=b[i])return FALSE;if(!a[i])return TRUE;}return FALSE;}
static EFI_STATUS EFIAPI Get(CHAR16 *name,EFI_GUID *guid,UINT32 *attrs,UINTN *n,VOID *out){
 CHECK(!memcmp(guid,&UaVendor,16));VOID *data=NULL;UINTN size=0;BOOLEAN exists=FALSE;
 if(Eq(name,PolicyName)){data=&Nv;size=96;exists=NvExists;*attrs=7;}
 else if(Eq(name,GuardName)){data=&Vol;size=96;exists=VolExists;*attrs=6;}
 else{CHECK(Eq(name,ReceiptName));data=&Rec;size=sizeof(Rec);exists=RecExists;*attrs=7;}
 if(!exists)return EFI_NOT_FOUND;
 if(*n<size){*n=size;return EFI_BUFFER_TOO_SMALL;}memcpy(out,data,size);*n=size;
 if(Fault==4 && Eq(name,PolicyName) && policyWrites)((UINT8 *)out)[32]^=1;
 return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Set(CHAR16 *name,EFI_GUID *guid,UINT32 attrs,UINTN n,VOID *data){
 CHECK(!memcmp(guid,&UaVendor,16));
 if(Eq(name,GuardName)){
  CHECK(attrs==6 && n==96);if(Fault==1)return EFI_DEVICE_ERROR;Vol=*(UA_BANK *)data;VolExists=TRUE;return EFI_SUCCESS;
 }
 if(Eq(name,PolicyName)){
  CHECK(attrs==7 && n==96);policyWrites++;if(Fault==2)return EFI_DEVICE_ERROR;
  Nv=*(UA_BANK *)data;NvExists=TRUE;if(Fault==3)return EFI_DEVICE_ERROR;return EFI_SUCCESS;
 }
 CHECK(Eq(name,ReceiptName) && attrs==7 && n==sizeof(Rec));
 if(Fault==5)return EFI_DEVICE_ERROR;Rec=*(UA_RECEIPT *)data;RecExists=TRUE;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Time(EFI_TIME *t,EFI_TIME_CAPABILITIES *c){(void)c;memset(t,0,sizeof(*t));t->Year=2026;return EFI_SUCCESS;}
static VOID Reset(VOID){
 Nv=(UA_BANK){.magic=UA_BANK_MAGIC,.version=1,.size=96,.enabled=1,.max=7,.epoch=1,.session=Session,.engine=-1};UaBankSeal(&Nv);
 NvExists=TRUE;VolExists=RecExists=FALSE;Fault=policyWrites=0;
 Runtime=(EFI_RUNTIME_SERVICES){.GetVariable=Get,.SetVariable=Set,.GetTime=Time};Table=(EFI_SYSTEM_TABLE){.RuntimeServices=&Runtime};
}
static UA_OPTIONS Options(VOID){return (UA_OPTIONS){.magic=UA_OPTIONS_MAGIC,.version=1,.size=24,.session=Session};}
int main(VOID){
 UA_OPTIONS opt=Options();Reset();
 for(UINT32 i=1;i<=7;i++){
  VolExists=FALSE;CHECK(UaOpen(&Table,&opt)==EFI_SUCCESS && UaEligible() && !UaWasSpent());
  CHECK(UaConsume()==EFI_SUCCESS && UaWasSpent() && Nv.used==i && Nv.attempt==8+i && UaBankValid(&Nv));
  CHECK(!memcmp(&Nv,&Vol,96));CHECK(UaConsume()!=EFI_SUCCESS);
  UINT8 digest[32]={1};CHECK(UaComplete(TRUE,0,31,1,TRUE,40000,digest)==EFI_SUCCESS);
  CHECK(UaHandoff()==EFI_SUCCESS && Rec.phase==4 && Rec.flags==31 && Rec.attempt==Nv.attempt);
  if(i==1){
   printf("BANK_HEX=");for(UINTN j=0;j<96;j++)printf("%02x",((UINT8 *)&Nv)[j]);printf("\nGUARD_HEX=");
   for(UINTN j=0;j<96;j++)printf("%02x",((UINT8 *)&Vol)[j]);printf("\nRECEIPT_HEX=");
   for(UINTN j=0;j<sizeof(Rec);j++)printf("%02x",((UINT8 *)&Rec)[j]);printf("\n");
  }
 }
 VolExists=FALSE;CHECK(UaOpen(&Table,&opt)!=EFI_SUCCESS && !UaEligible() && Nv.used==7);
 UA_BANK renewed;CHECK(UaAcknowledge(&Nv,&renewed,1000,Nv.attempt));Nv=renewed;
 CHECK(Nv.used==0 && Nv.epoch==2 && Nv.last_ack_attempt==15 && UaBankValid(&Nv));
 VolExists=FALSE;CHECK(UaOpen(&Table,&opt)==EFI_SUCCESS && UaConsume()==EFI_SUCCESS && Nv.attempt==17);
 CHECK(!UaAcknowledge(&Nv,&renewed,2000,Nv.attempt));
 CHECK(UaComplete(TRUE,0,31,1,TRUE,0,NULL)==EFI_SUCCESS);
 CHECK(!UaAcknowledge(&Nv,&renewed,1000,Nv.attempt));
 CHECK(UaOpen(&Table,&opt)==EFI_ALREADY_STARTED && !UaEligible() && Vol.outcome==UA_DENIED && Nv.used==1);
 for(unsigned f=1;f<=5;f++){
  Reset();if(f==1 || f==5)Fault=f;
  EFI_STATUS s=UaOpen(&Table,&opt);
  if(f==1){CHECK(s!=EFI_SUCCESS && UaGuardUnsafe() && !UaWasSpent());continue;}
  if(f==5){CHECK(s!=EFI_SUCCESS && !UaEligible() && Nv.used==0);continue;}
  CHECK(s==EFI_SUCCESS);Fault=f;CHECK(UaConsume()!=EFI_SUCCESS && !UaWasSpent());
  CHECK(policyWrites==1); /* Before/after-write ambiguity never authorizes hardware. */
 }
 Reset();CHECK(UaOpen(&Table,&opt)==EFI_SUCCESS && UaConsume()==EFI_SUCCESS);
 CHECK(UaComplete(FALSE,-5,2,1,TRUE,0,NULL)==EFI_SUCCESS && Nv.enabled==0 && Nv.outcome==UA_FAILED);
 CHECK(!UaAcknowledge(&Nv,&renewed,2000,Nv.attempt));VolExists=FALSE;CHECK(UaOpen(&Table,&opt)!=EFI_SUCCESS);
 Reset();Nv.used=1;Nv.attempt=9;Nv.outcome=UA_INFLIGHT;UaBankSeal(&Nv);
 CHECK(UaOpen(&Table,&opt)==EFI_SUCCESS);Fault=2;CHECK(UaConsume()!=EFI_SUCCESS && !UaWasSpent());
 Reset();Nv.used=1;Nv.attempt=9;Nv.outcome=UA_INFLIGHT;UaBankSeal(&Nv);
 CHECK(UaOpen(&Table,&opt)==EFI_SUCCESS);Fault=3;CHECK(UaConsume()!=EFI_SUCCESS && Nv.used==2 && !UaWasSpent());
 Fault=0;CHECK(UaDisarm()==EFI_SUCCESS && Nv.used==2 && Nv.enabled==0);
 /* Byte corruptions and valid-CRC invalid structures all refuse. */
 Reset();for(UINTN i=0;i<96;i++){UA_BANK bad=Nv;((UINT8 *)&bad)[i]^=1;CHECK(!UaBankValid(&bad));}
 for(UINT32 count=8;count<100;count++){UA_BANK bad=Nv;bad.used=count;UaBankSeal(&bad);CHECK(!UaBankValid(&bad));}
 Reset();opt.session.Data1++;CHECK(UaOpen(&Table,&opt)!=EFI_SUCCESS && !UaEligible());
 printf("UR4-r2 policy %u checks PASS; seven spends, eighth refused, renewal, same-boot denial, ambiguous writes.\n",checks);return 0;
}
