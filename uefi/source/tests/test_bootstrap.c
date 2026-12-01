// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include "../bootstrap.c"
#define CHECK(v) do{Checks++;if(!(v)){fprintf(stderr,"bootstrap mode%u line%d: %s\n",Mode,__LINE__,#v);exit(1);}}while(0)
enum{OK,RETRY,LAST,EXHAUSTED,DISABLED,BAD_BANK,WRONG_SESSION,FOREIGN_NEXT,BAD_ENTRY,WRONG_CHILD,LOAD_FAIL,RETURNED,
 WRITE_BEFORE,WRITE_AFTER,READBACK_BAD,TRACE_FAIL,NO_SOURCE,OTHER_DISK,BAD_OPTIONS,BAD_CURRENT_ATTR,STALE_GUARD,COUNT};
#pragma pack(push,1)
typedef struct {EFI_DEVICE_PATH_PROTOCOL hardware;NVME_NAMESPACE_DEVICE_PATH nvme;HARDDRIVE_DEVICE_PATH hd;EFI_DEVICE_PATH_PROTOCOL end;} PATH;
#pragma pack(pop)
static PATH SourcePath,TargetPath;static EFI_LOADED_IMAGE_PROTOCOL Self,Child;
static EFI_BOOT_SERVICES Bs;static EFI_RUNTIME_SERVICES Rt;static EFI_SYSTEM_TABLE St;
static UA_OPTIONS Options;static UA_BANK Nv;static UINT8 Option[1024],TraceBytes[64];static UINTN OptionSize;
static BOOLEAN NextExists;static UINT16 Next;static EFI_HANDLE Handles[2];
static unsigned Checks,Mode,Loads,Starts,Deletes,QueueWrites,JournalWrites;static jmp_buf Escape;
static BOOLEAN Eq(CHAR16 *a,const CHAR16 *b){for(UINTN i=0;i<64;i++){if(a[i]!=b[i])return FALSE;if(!a[i])return TRUE;}return FALSE;}
static PATH Make(BOOLEAN source){
 PATH p={0};p.hardware=(EFI_DEVICE_PATH_PROTOCOL){1,1,{4,0}};
 p.nvme.Header=(EFI_DEVICE_PATH_PROTOCOL){3,MSG_NVME_NAMESPACE_DP,{sizeof(p.nvme),0}};p.nvme.NamespaceId=1;
 p.hd.Header=(EFI_DEVICE_PATH_PROTOCOL){4,1,{42,0}};p.hd.PartitionNumber=source?4:1;
 p.hd.PartitionStart=source?321332969472ULL/512:2048;p.hd.PartitionSize=source?805306368ULL/512:204800;
 p.hd.MBRType=p.hd.SignatureType=2;memcpy(p.hd.Signature,source?&UaSource:&UaWindows,16);
 p.end=(EFI_DEVICE_PATH_PROTOCOL){0x7f,0xff,{4,0}};return p;
}
static EFI_STATUS EFIAPI Protocol(EFI_HANDLE h,EFI_GUID *g,VOID **out){
 *out=NULL;if(!memcmp(g,&LoadedGuid,16)){if(h==(VOID *)1)*out=&Self;if(h==(VOID *)2)*out=&Child;}
 if(!memcmp(g,&PathGuid,16)){if(h==(VOID *)16)*out=&SourcePath;if(h==(VOID *)32)*out=&TargetPath;}
 return *out?EFI_SUCCESS:EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI Locate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *g,VOID *key,UINTN *n,EFI_HANDLE **out){
 CHECK(type==ByProtocol && !key && !memcmp(g,&FsGuid,16));*n=2;*out=Handles;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Free(VOID *p){CHECK(p==Handles);return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Get(CHAR16 *name,EFI_GUID *guid,UINT32 *attrs,UINTN *n,VOID *out){
 const VOID *data=NULL;UINTN size=0;UINT16 current=0x7300;
 if(!memcmp(guid,&Global,16)){
  if(Eq(name,L"BootCurrent")){data=&current;size=2;*attrs=Mode==BAD_CURRENT_ATTR?7:6;}
  else if(Eq(name,L"Boot7300")){data=Option;size=OptionSize;*attrs=7;}
  else if(Eq(name,L"BootNext")){if(!NextExists)return EFI_NOT_FOUND;data=&Next;size=2;*attrs=7;}
  else return EFI_NOT_FOUND;
 }else{
  CHECK(!memcmp(guid,&UaVendor,16));*attrs=7;
  if(Eq(name,L"GuUr4Policy")){data=&Nv;size=96;}
  else if(Eq(name,L"GuUr4BootGuard")){if(Mode!=STALE_GUARD)return EFI_NOT_FOUND;data=&Nv;size=96;*attrs=6;}
  else{CHECK(Eq(name,L"GuUr4RouteTrace"));data=TraceBytes;size=64;}
 }
 if(*n<size){*n=size;return EFI_BUFFER_TOO_SMALL;}memcpy(out,data,size);*n=size;
 if(Mode==READBACK_BAD && Eq(name,L"BootNext") && QueueWrites)((UINT8 *)out)[0]^=1;
 return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Set(CHAR16 *name,EFI_GUID *guid,UINT32 attrs,UINTN n,VOID *data){
 if(!memcmp(guid,&Global,16)){
  CHECK(Eq(name,L"BootNext"));
  if(!n){CHECK(!attrs && !data);Deletes++;NextExists=FALSE;return EFI_SUCCESS;}
  CHECK(attrs==7 && n==2);QueueWrites++;if(Mode==WRITE_BEFORE)return EFI_DEVICE_ERROR;
  memcpy(&Next,data,2);NextExists=TRUE;if(Mode==WRITE_AFTER)return EFI_DEVICE_ERROR;return EFI_SUCCESS;
 }
 CHECK(!memcmp(guid,&UaVendor,16));if(Eq(name,L"GuUr4Policy")){JournalWrites++;CHECK(FALSE);}
 CHECK(Eq(name,L"GuUr4RouteTrace") && attrs==7 && n==64);
 if(Mode==TRACE_FAIL)return EFI_DEVICE_ERROR;memcpy(TraceBytes,data,64);return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Load(BOOLEAN policy,EFI_HANDLE parent,EFI_DEVICE_PATH_PROTOCOL *path,VOID *buf,UINTN n,EFI_HANDLE *out){
 Loads++;CHECK(!policy && parent==(VOID *)1 && !buf && !n);CHECK(!memcmp(path,&SourcePath,sizeof(PATH)-4));
 EFI_DEVICE_PATH_PROTOCOL *node=(VOID *)((UINT8 *)path+sizeof(PATH)-4);
 CHECK(node->Type==4 && node->SubType==4 && !memcmp((UINT8 *)node+4,EngineFile,sizeof(EngineFile)));
 *out=(VOID *)2;return Mode==LOAD_FAIL?EFI_LOAD_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Start(EFI_HANDLE h,UINTN *size,CHAR16 **data){
 Starts++;CHECK(h==(VOID *)2 && !size && !data && Child.LoadOptionsSize==24 && !memcmp(Child.LoadOptions,&Options,24));
 CHECK(NextExists==(Nv.used+1<7));if(NextExists)CHECK(Next==0x7300);
 CHECK(!JournalWrites);if(Mode==RETURNED)return EFI_SUCCESS;
 UA_BANK spent;CHECK(UaNext(&Nv,&spent));Nv=spent;longjmp(Escape,1);
}
static EFI_STATUS EFIAPI Unload(EFI_HANDLE h){CHECK(h==(VOID *)2);return EFI_SUCCESS;}
static VOID Reset(VOID){
 Loads=Starts=Deletes=QueueWrites=JournalWrites=0;NextExists=FALSE;Next=0;memset(TraceBytes,0,64);
 SourcePath=Make(TRUE);TargetPath=Make(FALSE);Options=(UA_OPTIONS){.magic=UA_OPTIONS_MAGIC,.version=1,.size=24,.session={1,2,3,{4}}};
 Nv=(UA_BANK){.magic=UA_BANK_MAGIC,.version=1,.size=96,.enabled=1,.max=7,.epoch=1,.session=Options.session,.engine=-1};UaBankSeal(&Nv);
 Self=(EFI_LOADED_IMAGE_PROTOCOL){.DeviceHandle=(VOID *)16,.LoadOptions=&Options,.LoadOptionsSize=24};
 Child=(EFI_LOADED_IMAGE_PROTOCOL){.DeviceHandle=(VOID *)16};Handles[0]=(VOID *)16;Handles[1]=(VOID *)32;
 Bs=(EFI_BOOT_SERVICES){.HandleProtocol=Protocol,.LocateHandleBuffer=Locate,.FreePool=Free,.LoadImage=Load,.StartImage=Start,.UnloadImage=Unload};
 Rt=(EFI_RUNTIME_SERVICES){.GetVariable=Get,.SetVariable=Set};St=(EFI_SYSTEM_TABLE){.BootServices=&Bs,.RuntimeServices=&Rt};
 UINT32 active=1;UINT16 length=42+4+sizeof(ShimFile)+4;const CHAR16 desc[]=L"GA104 UR4 automatic unlock";
 memcpy(Option,&active,4);memcpy(Option+4,&length,2);UINTN at=6;memcpy(Option+at,desc,sizeof(desc));at+=sizeof(desc);
 memcpy(Option+at,&SourcePath.hd,42);at+=42;EFI_DEVICE_PATH_PROTOCOL f={4,4,{4+sizeof(ShimFile),0}};
 memcpy(Option+at,&f,4);at+=4;memcpy(Option+at,ShimFile,sizeof(ShimFile));at+=sizeof(ShimFile);
 memcpy(Option+at,&SourcePath.end,4);at+=4;memcpy(Option+at,&Options,24);OptionSize=at+24;
}
int main(VOID){
 for(Mode=0;Mode<COUNT;Mode++){
  Reset();switch(Mode){
   case RETRY:Nv.used=5;Nv.attempt=13;Nv.outcome=UA_INFLIGHT;UaBankSeal(&Nv);break;
   case LAST:Nv.used=6;Nv.attempt=14;Nv.outcome=UA_INFLIGHT;UaBankSeal(&Nv);break;
   case EXHAUSTED:Nv.used=7;Nv.attempt=15;Nv.outcome=UA_INFLIGHT;UaBankSeal(&Nv);break;
   case DISABLED:Nv.enabled=0;UaBankSeal(&Nv);break;case BAD_BANK:Nv.crc32++;break;
   case WRONG_SESSION:Nv.session.Data1++;UaBankSeal(&Nv);break;
   case FOREIGN_NEXT:NextExists=TRUE;Next=5;break;case BAD_ENTRY:Option[OptionSize-1]^=1;break;
   case WRONG_CHILD:Child.DeviceHandle=(VOID *)32;break;case NO_SOURCE:Handles[0]=(VOID *)32;break;
   case OTHER_DISK:TargetPath.nvme.NamespaceId++;break;case BAD_OPTIONS:Self.LoadOptionsSize--;break;default:break;
  }
  if(setjmp(Escape)==0){CHECK(bootstrap_main((VOID *)1,&St)!=EFI_SUCCESS);CHECK(Mode>LAST);}
  else CHECK(Mode<=LAST && Starts==1);
  CHECK(!JournalWrites && Loads<=1 && Starts<=1);
  if(Mode==FOREIGN_NEXT)CHECK(NextExists && Next==5 && !Deletes && !QueueWrites);
  if(Mode==EXHAUSTED || Mode==DISABLED || Mode==BAD_BANK || Mode==WRONG_SESSION)CHECK(!Loads && !QueueWrites);
  if(Mode==LAST)CHECK(!NextExists && Nv.used==7);
 }
 Mode=OK;Reset();for(unsigned i=0;i<7;i++){
  NextExists=FALSE; /* Firmware consumes BootNext before each full entry. */
  if(setjmp(Escape)==0){bootstrap_main((VOID *)1,&St);CHECK(FALSE);}
  CHECK(Nv.used==i+1 && NextExists==(i<6));Loads=Starts=0;
 }
 NextExists=FALSE;CHECK(bootstrap_main((VOID *)1,&St)!=EFI_SUCCESS && !Starts && Nv.used==7);
 printf("OPTION_HEX=");for(UINTN i=0;i<OptionSize;i++)printf("%02x",Option[i]);printf("\n");
 printf("bootstrap %u checks / %u cases + seven-reset sequence PASS; no journal writes.\n",Checks,COUNT);return 0;
}
