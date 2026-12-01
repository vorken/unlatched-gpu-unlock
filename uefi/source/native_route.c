// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#include "native_route.h"
#include <Protocol/DevicePath.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#define IrSourceGuid UaSource
#define IrWindowsGuid UaWindows
static const CHAR16 IrWindowsFile[]=L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi";
static EFI_GUID PathGuid=EFI_DEVICE_PATH_PROTOCOL_GUID,FsGuid=EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,
                LoadedGuid=EFI_LOADED_IMAGE_PROTOCOL_GUID;
/* Keep the configured target address in relocatable data. Firmware PE loaders
 * can then relocate this image using a real ADDR64 relocation. */
static const CHAR16 *volatile WindowsPath=IrWindowsFile;
typedef struct {EFI_HANDLE handle;EFI_DEVICE_PATH_PROTOCOL *path;UINTN bytes,prefix;} IR_PART;

static BOOLEAN IrPath(EFI_DEVICE_PATH_PROTOCOL *path,BOOLEAN source,UINTN *bytes,UINTN *prefix) {
  UINTN offset=0;BOOLEAN hd=FALSE,nvme=FALSE;
  if(!path || !bytes || !prefix)return FALSE;
  for(UINTN i=0;i<64 && offset<=4092;i++) {
    EFI_DEVICE_PATH_PROTOCOL *node=(VOID *)((UINT8 *)path+offset);
    UINTN n=node->Length[0]+((UINTN)node->Length[1]<<8);
    if(n<4 || n>4096-offset)return FALSE;
    if(node->Type==END_DEVICE_PATH_TYPE) {
      if(n!=4 || node->SubType!=END_ENTIRE_DEVICE_PATH_SUBTYPE || !hd || !nvme)return FALSE;
      *bytes=offset+4;return TRUE;
    }
    if(hd)return FALSE; /* Partition device handles end after the HD node. */
    if(node->Type==MESSAGING_DEVICE_PATH) {
      if(node->SubType==MSG_USB_DP || node->SubType==MSG_USB_CLASS_DP || node->SubType==MSG_USB_WWID_DP)return FALSE;
      if(node->SubType==MSG_NVME_NAMESPACE_DP) {
        if(n!=sizeof(NVME_NAMESPACE_DEVICE_PATH) || nvme)return FALSE;
        nvme=TRUE;
      }
    }
    if(node->Type==MEDIA_DEVICE_PATH) {
      if(node->SubType!=MEDIA_HARDDRIVE_DP || n!=sizeof(HARDDRIVE_DEVICE_PATH))return FALSE;
      HARDDRIVE_DEVICE_PATH part;memcpy(&part,node,sizeof(part));
      if(!nvme || part.MBRType!=2 || part.SignatureType!=2 ||
         !part.PartitionNumber ||
         part.PartitionStart!=(source?321332969472ULL/512:2048ULL) ||
         part.PartitionSize!=(source?805306368ULL/512:204800ULL) ||
         memcmp(part.Signature,source?&IrSourceGuid:&IrWindowsGuid,16))return FALSE;
      hd=TRUE;*prefix=offset;
    }
    offset+=n;
  }
  return FALSE;
}
static EFI_STATUS IrFind(EFI_BOOT_SERVICES *bs,IR_PART *source,IR_PART *target) {
  UINTN count=0;EFI_HANDLE *handles=NULL;
  EFI_STATUS status=bs->LocateHandleBuffer(ByProtocol,&FsGuid,NULL,&count,&handles);
  if(status!=EFI_SUCCESS || !handles || !count || count>256) {
    if(handles)bs->FreePool(handles);
    return status==EFI_SUCCESS?EFI_UNSUPPORTED:status;
  }
  UINTN sources=0,targets=0;
  for(UINTN i=0;i<count;i++) {
    EFI_DEVICE_PATH_PROTOCOL *path=NULL;UINTN bytes=0,prefix=0;
    if(bs->HandleProtocol(handles[i],&PathGuid,(VOID **)&path)!=EFI_SUCCESS || !path)continue;
    if(IrPath(path,TRUE,&bytes,&prefix)){sources++;*source=(IR_PART){handles[i],path,bytes,prefix};}
    if(IrPath(path,FALSE,&bytes,&prefix)){targets++;*target=(IR_PART){handles[i],path,bytes,prefix};}
  }
  status=bs->FreePool(handles);
  if(status!=EFI_SUCCESS)return status;
  if(sources!=1 || targets!=1 || source->handle==target->handle || source->prefix!=target->prefix ||
     memcmp(source->path,target->path,source->prefix))return EFI_NOT_FOUND;
  return EFI_SUCCESS;
}
static EFI_SYSTEM_TABLE *UaTable;
static IR_PART UaSourcePart,UaTargetPart;
static EFI_HANDLE UaChild;
EFI_STATUS UaRouteOpen(EFI_HANDLE image,EFI_SYSTEM_TABLE *table,UA_OPTIONS *options){
 UaTable=table;UaChild=NULL;memset(options,0,sizeof(*options));
 EFI_BOOT_SERVICES *bs=table->BootServices;
 if(!bs || !bs->LoadImage || !bs->StartImage || !bs->UnloadImage || !bs->HandleProtocol || !bs->LocateHandleBuffer || !bs->FreePool)return EFI_UNSUPPORTED;
 EFI_LOADED_IMAGE_PROTOCOL *self=NULL;EFI_STATUS s=bs->HandleProtocol(image,&LoadedGuid,(VOID **)&self);
 if(s!=EFI_SUCCESS || !self || !self->LoadOptions || self->LoadOptionsSize!=24)return EFI_ACCESS_DENIED;
 memcpy(options,self->LoadOptions,24);
 if(options->magic!=UA_OPTIONS_MAGIC || options->version!=1 || options->size!=24 || !UaNonzeroGuid(&options->session))return EFI_ACCESS_DENIED;
 s=IrFind(bs,&UaSourcePart,&UaTargetPart);
 if(s!=EFI_SUCCESS || self->DeviceHandle!=UaSourcePart.handle)return EFI_ACCESS_DENIED;
 static UINT8 path[4096];UINTN size=4+sizeof(IrWindowsFile),at=UaTargetPart.bytes-4;
 if(at>sizeof(path)-size-4)return EFI_BAD_BUFFER_SIZE;
 memcpy(path,UaTargetPart.path,at);
 EFI_DEVICE_PATH_PROTOCOL file={MEDIA_DEVICE_PATH,MEDIA_FILEPATH_DP,{(UINT8)size,(UINT8)(size>>8)}};
 memcpy(path+at,&file,4);at+=4;memcpy(path+at,WindowsPath,sizeof(IrWindowsFile));at+=sizeof(IrWindowsFile);
 EFI_DEVICE_PATH_PROTOCOL end={END_DEVICE_PATH_TYPE,END_ENTIRE_DEVICE_PATH_SUBTYPE,{4,0}};memcpy(path+at,&end,4);
 s=bs->LoadImage(FALSE,image,(VOID *)path,NULL,0,&UaChild);
 if(s!=EFI_SUCCESS || !UaChild || UaChild==image){if(UaChild && UaChild!=image)bs->UnloadImage(UaChild);UaChild=NULL;return EFI_LOAD_ERROR;}
 EFI_LOADED_IMAGE_PROTOCOL *child=NULL;s=bs->HandleProtocol(UaChild,&LoadedGuid,(VOID **)&child);
 if(s!=EFI_SUCCESS || !child || child->DeviceHandle!=UaTargetPart.handle){bs->UnloadImage(UaChild);UaChild=NULL;return EFI_SECURITY_VIOLATION;}
 child->LoadOptions=NULL;child->LoadOptionsSize=0;return EFI_SUCCESS;
}
BOOLEAN UaSourceAllowed(EFI_SYSTEM_TABLE *table,EFI_HANDLE device){
 EFI_DEVICE_PATH_PROTOCOL *path=NULL;UINTN bytes=0,prefix=0;
 return table==UaTable && device==UaSourcePart.handle && table->BootServices->HandleProtocol(device,&PathGuid,(VOID **)&path)==EFI_SUCCESS && IrPath(path,TRUE,&bytes,&prefix);
}
EFI_STATUS UaRouteStart(VOID){
 if(!UaTable || !UaChild)return EFI_NOT_READY;
 EFI_BOOT_SERVICES *bs=UaTable->BootServices;IR_PART source={0},target={0};EFI_STATUS s=IrFind(bs,&source,&target);
 EFI_LOADED_IMAGE_PROTOCOL *child=NULL;
 if(s!=EFI_SUCCESS || source.handle!=UaSourcePart.handle || target.handle!=UaTargetPart.handle || bs->HandleProtocol(UaChild,&LoadedGuid,(VOID **)&child)!=EFI_SUCCESS || !child || child->DeviceHandle!=target.handle)return EFI_SECURITY_VIOLATION;
 s=bs->StartImage(UaChild,NULL,NULL);bs->UnloadImage(UaChild);UaChild=NULL;return s==EFI_SUCCESS?EFI_ABORTED:s;
}
