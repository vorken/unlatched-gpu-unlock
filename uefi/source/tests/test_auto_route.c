// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <stdlib.h>
#include <setjmp.h>
#include "../native_route.c"
#define CHECK(v) do{checks++;if(!(v)){fprintf(stderr,"route mode%u line%d: %s\n",mode,__LINE__,#v);exit(1);}}while(0)
enum{TRANSFER,RENUMBER_SOURCE,RENUMBER_TARGET,RETURNED,BAD_MAGIC,BAD_OPTIONS,NO_SOURCE,NO_TARGET,DUP_SOURCE,DUP_TARGET,OTHER_DISK,USB_SOURCE,BAD_SOURCE_GUID,BAD_TARGET_GUID,BAD_GEOMETRY,ZERO_NUMBER,LOAD_FAIL,CHILD_WRONG,NO_START,COUNT};
#pragma pack(push,1)
typedef struct {EFI_DEVICE_PATH_PROTOCOL hardware;NVME_NAMESPACE_DEVICE_PATH nvme;HARDDRIVE_DEVICE_PATH hd;EFI_DEVICE_PATH_PROTOCOL end;} PATH;
#pragma pack(pop)
static PATH SourcePath,TargetPath;static EFI_LOADED_IMAGE_PROTOCOL Self,Child;
static EFI_BOOT_SERVICES Bs;static EFI_SYSTEM_TABLE Table;static UA_OPTIONS Options;
static EFI_HANDLE Handles[4];static UINTN HandleCount;static unsigned mode,checks,loads,starts,unloads;static jmp_buf escape;
static PATH Make(BOOLEAN source){
 PATH p={0};p.hardware=(EFI_DEVICE_PATH_PROTOCOL){HARDWARE_DEVICE_PATH,1,{4,0}};
 p.nvme.Header=(EFI_DEVICE_PATH_PROTOCOL){MESSAGING_DEVICE_PATH,MSG_NVME_NAMESPACE_DP,{sizeof(p.nvme),0}};p.nvme.NamespaceId=1;
 p.hd.Header=(EFI_DEVICE_PATH_PROTOCOL){MEDIA_DEVICE_PATH,MEDIA_HARDDRIVE_DP,{42,0}};p.hd.PartitionNumber=source?4:1;
 p.hd.PartitionStart=source?321332969472ULL/512:2048;p.hd.PartitionSize=source?805306368ULL/512:204800;
 p.hd.MBRType=p.hd.SignatureType=2;memcpy(p.hd.Signature,source?&UaSource:&UaWindows,16);
 p.end=(EFI_DEVICE_PATH_PROTOCOL){END_DEVICE_PATH_TYPE,END_ENTIRE_DEVICE_PATH_SUBTYPE,{4,0}};return p;
}
static EFI_STATUS EFIAPI Protocol(EFI_HANDLE h,EFI_GUID *g,VOID **out){
 *out=NULL;if(!memcmp(g,&LoadedGuid,16)){if(h==(VOID *)1)*out=&Self;if(h==(VOID *)2)*out=&Child;}
 if(!memcmp(g,&PathGuid,16)){if(h==(VOID *)16 || h==(VOID *)17)*out=&SourcePath;if(h==(VOID *)32 || h==(VOID *)33)*out=&TargetPath;}
 return *out?EFI_SUCCESS:EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI Locate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *g,VOID *key,UINTN *n,EFI_HANDLE **out){CHECK(type==ByProtocol && !key && !memcmp(g,&FsGuid,16));*n=HandleCount;*out=Handles;return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Free(VOID *p){CHECK(p==Handles);return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Load(BOOLEAN policy,EFI_HANDLE parent,EFI_DEVICE_PATH_PROTOCOL *path,VOID *buf,UINTN n,EFI_HANDLE *out){
 loads++;CHECK(!policy && parent==(VOID *)1 && !buf && !n);CHECK(!memcmp(path,&TargetPath,sizeof(PATH)-4));
 EFI_DEVICE_PATH_PROTOCOL *node=(VOID *)((UINT8 *)path+sizeof(PATH)-4);CHECK(node->Type==4 && node->SubType==4 && !memcmp((UINT8 *)node+4,IrWindowsFile,sizeof(IrWindowsFile)));
 *out=(VOID *)2;return mode==LOAD_FAIL?EFI_LOAD_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Start(EFI_HANDLE h,UINTN *size,CHAR16 **data){
 starts++;CHECK(h==(VOID *)2 && !size && !data && !Child.LoadOptions && !Child.LoadOptionsSize);
 if(mode!=RETURNED)longjmp(escape,1);return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Unload(EFI_HANDLE h){CHECK(h==(VOID *)2);unloads++;return EFI_SUCCESS;}
int main(VOID){
 for(mode=0;mode<COUNT;mode++){
  loads=starts=unloads=0;SourcePath=Make(TRUE);TargetPath=Make(FALSE);
  Options=(UA_OPTIONS){.magic=UA_OPTIONS_MAGIC,.version=1,.size=24,.session={1,2,3,{4}}};
  Self=(EFI_LOADED_IMAGE_PROTOCOL){.DeviceHandle=(VOID *)16,.LoadOptions=&Options,.LoadOptionsSize=24};Child=(EFI_LOADED_IMAGE_PROTOCOL){.DeviceHandle=(VOID *)32,.LoadOptions=(VOID *)99,.LoadOptionsSize=12};
  Handles[0]=(VOID *)16;Handles[1]=(VOID *)32;HandleCount=2;
  Bs=(EFI_BOOT_SERVICES){.HandleProtocol=Protocol,.LocateHandleBuffer=Locate,.FreePool=Free,.LoadImage=Load,.StartImage=Start,.UnloadImage=Unload};Table=(EFI_SYSTEM_TABLE){.BootServices=&Bs};
  switch(mode){
   case RENUMBER_SOURCE:SourcePath.hd.PartitionNumber=5;break;case RENUMBER_TARGET:TargetPath.hd.PartitionNumber=8;break;
   case BAD_MAGIC:Options.magic++;break;case BAD_OPTIONS:Self.LoadOptionsSize--;break;
   case NO_SOURCE:Handles[0]=(VOID *)32;HandleCount=1;break;case NO_TARGET:HandleCount=1;break;
   case DUP_SOURCE:Handles[2]=(VOID *)17;HandleCount=3;Self.DeviceHandle=(VOID *)17;break;
   case DUP_TARGET:Handles[2]=(VOID *)33;HandleCount=3;Child.DeviceHandle=(VOID *)33;break;
   case OTHER_DISK:TargetPath.nvme.NamespaceId=2;break;case USB_SOURCE:SourcePath.hardware.Type=3;SourcePath.hardware.SubType=MSG_USB_DP;break;
   case BAD_SOURCE_GUID:SourcePath.hd.Signature[0]^=1;break;case BAD_TARGET_GUID:TargetPath.hd.Signature[0]^=1;break;
   case BAD_GEOMETRY:SourcePath.hd.PartitionSize++;break;case ZERO_NUMBER:SourcePath.hd.PartitionNumber=0;break;
   case CHILD_WRONG:Child.DeviceHandle=(VOID *)16;break;case NO_START:Bs.StartImage=NULL;break;default:break;
  }
  if(setjmp(escape)==0){UA_OPTIONS got;EFI_STATUS s=UaRouteOpen((VOID *)1,&Table,&got);
   if(mode<=RETURNED){CHECK(s==EFI_SUCCESS && UaSourceAllowed(&Table,Self.DeviceHandle));CHECK(UaRouteStart()==EFI_ABORTED && mode==RETURNED);}
   else CHECK(s!=EFI_SUCCESS && !starts);
  }else CHECK(mode<=RENUMBER_TARGET && starts==1 && loads==1);
  CHECK(loads<=1 && starts<=1 && unloads<=1);
 }
 printf("UR4 native route %u checks / %u cases PASS including number changes.\n",checks,COUNT);return 0;
}
