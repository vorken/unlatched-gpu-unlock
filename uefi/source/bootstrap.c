// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
/* GPL-2.0-only. No GPU operations: bounded BootNext dispatcher for sealed UR4. */
#include "native_route.c"
static EFI_GUID Global={0x8be4df61,0x93ca,0x11d2,{0xaa,0x0d,0x00,0xe0,0x98,0x03,0x2b,0x8c}};
static const CHAR16 ShimFile[]=L"\\EFI\\GA104\\UR4\\AUTO-BOOT.efi";
static const CHAR16 EngineFile[]=L"\\EFI\\GA104\\UR4\\GA104-UR4.efi";
static const CHAR16 *volatile BootEnginePath=EngineFile; /* Real ADDR64 relocation. */
static CHAR16 NextName[]=L"BootNext",CurrentName[]=L"BootCurrent",BankName[]=L"GuUr4Policy",TraceName[]=L"GuUr4RouteTrace",PriorGuardName[]=L"GuUr4BootGuard";
#pragma pack(push,1)
typedef struct {UINT32 magic;UINT16 version,size;EFI_GUID session;UINT32 phase,used;UINT16 entry,reserved;
 UINT32 flags;UINT64 status,child_status;UINT32 crc32,reserved2;} BOOT_TRACE;
#pragma pack(pop)
_Static_assert(sizeof(BOOT_TRACE)==64,"route trace ABI");
static EFI_RUNTIME_SERVICES *BootRt;
static BOOT_TRACE Trace;
static BOOLEAN MatchedEntry;
static UINT16 BootId;
static EFI_STATUS BootRead(CHAR16 *name,EFI_GUID *guid,UINT32 wanted,VOID *data,UINTN size){
 UINT32 attrs=0;UINTN n=size;EFI_STATUS s=BootRt->GetVariable(name,guid,&attrs,&n,data);
 return s!=EFI_SUCCESS?s:(attrs==wanted && n==size?EFI_SUCCESS:EFI_COMPROMISED_DATA);
}
static EFI_STATUS BootWrite(CHAR16 *name,EFI_GUID *guid,const VOID *data,UINTN size){
 UINT8 check[96];if(size>sizeof(check))return EFI_INVALID_PARAMETER;
 EFI_STATUS s=BootRt->SetVariable(name,guid,7,size,(VOID *)data);
 if(s!=EFI_SUCCESS)return s;
 s=BootRead(name,guid,7,check,size);
 return s!=EFI_SUCCESS?s:(!memcmp(check,data,size)?EFI_SUCCESS:EFI_COMPROMISED_DATA);
}
static EFI_STATUS BootTrace(UINT32 phase,EFI_STATUS status){
 Trace.phase=phase;Trace.status=status;Trace.crc32=0;Trace.crc32=UaCrc(&Trace,sizeof(Trace));
 return BootWrite(TraceName,&UaVendor,&Trace,sizeof(Trace));
}
static UINT16 Read16(const UINT8 *b){UINT16 v;memcpy(&v,b,2);return v;}
static UINT32 Read32(const UINT8 *b){UINT32 v;memcpy(&v,b,4);return v;}
static BOOLEAN BootEntryMatches(const UINT8 *b,UINTN n,const UA_OPTIONS *options){
 if(n<6 || Read32(b)!=1)return FALSE;
 UINTN pathBytes=Read16(b+4),at=6;
 while(at+2<=n && at<262 && Read16(b+at))at+=2;
 if(at+2>n || at>=262)return FALSE;at+=2;
 if(pathBytes!=42+4+sizeof(ShimFile)+4 || at+pathBytes+24!=n)return FALSE;
 HARDDRIVE_DEVICE_PATH hd;memcpy(&hd,b+at,42);
 if(hd.Header.Type!=4 || hd.Header.SubType!=1 || Read16(hd.Header.Length)!=42 || !hd.PartitionNumber ||
    hd.PartitionStart!=321332969472ULL/512 || hd.PartitionSize!=805306368ULL/512 ||
    hd.MBRType!=2 || hd.SignatureType!=2 || memcmp(hd.Signature,&UaSource,16))return FALSE;
 at+=42;if(b[at]!=4 || b[at+1]!=4 || Read16(b+at+2)!=4+sizeof(ShimFile))return FALSE;at+=4;
 for(UINTN i=0;i<sizeof(ShimFile)/2;i++){
  UINT16 got=Read16(b+at+2*i),want=ShimFile[i];
  if(got>='a' && got<='z')got-=32;if(want>='a' && want<='z')want-=32;
  if(got!=want)return FALSE;
 }
 at+=sizeof(ShimFile);
 if(b[at]!=0x7f || b[at+1]!=0xff || Read16(b+at+2)!=4)return FALSE;
 return !memcmp(b+at+4,options,24);
}
static EFI_STATUS BootOwnEntry(const UA_OPTIONS *options){
 EFI_STATUS s=BootRead(CurrentName,&Global,6,&BootId,2);if(s!=EFI_SUCCESS)return s;
 CHAR16 name[]=L"Boot0000";for(UINTN i=0;i<4;i++)name[4+i]=L"0123456789ABCDEF"[(BootId>>((3-i)*4))&15];
 UINT8 option[1024];UINTN n=sizeof(option);UINT32 attrs=0;
 s=BootRt->GetVariable(name,&Global,&attrs,&n,option);
 if(s!=EFI_SUCCESS)return s;
 if(attrs!=7 || n>sizeof(option) || !BootEntryMatches(option,n,options))return EFI_ACCESS_DENIED;
 MatchedEntry=TRUE;Trace.entry=BootId;return EFI_SUCCESS;
}
static EFI_STATUS BootQueue(BOOLEAN queue){
 UINT16 next=0;EFI_STATUS s=BootRead(NextName,&Global,7,&next,2);
 if(s!=EFI_NOT_FOUND && s!=EFI_SUCCESS)return s;
 if(s==EFI_SUCCESS && next!=BootId)return EFI_ACCESS_DENIED; /* Preserve foreign intent. */
 if(queue){s=BootWrite(NextName,&Global,&BootId,2);if(s==EFI_SUCCESS)Trace.flags|=1;return s;}
 if(s==EFI_NOT_FOUND)return EFI_SUCCESS;
 s=BootRt->SetVariable(NextName,&Global,0,0,NULL);if(s!=EFI_SUCCESS)return s;
 s=BootRead(NextName,&Global,7,&next,2);return s==EFI_NOT_FOUND?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
static EFI_STATUS BootFail(EFI_STATUS status){
 /* Never overwrite foreign BootNext. Clear only this validated dispatcher's
  * own queued retry after a load/validation/returned-child failure. */
 if(MatchedEntry){EFI_STATUS clear=BootQueue(FALSE);if(clear!=EFI_SUCCESS && clear!=EFI_ACCESS_DENIED)status=clear;}
 BootTrace(8,status);return status==EFI_SUCCESS?EFI_ABORTED:status;
}
EFI_STATUS EFIAPI bootstrap_main(EFI_HANDLE image,EFI_SYSTEM_TABLE *table){
 if(!table || !table->BootServices || !table->RuntimeServices)return EFI_UNSUPPORTED;
 EFI_BOOT_SERVICES *bs=table->BootServices;BootRt=table->RuntimeServices;MatchedEntry=FALSE;BootId=0;
 Trace=(BOOT_TRACE){.magic=0x33545547,.version=1,.size=64,.used=0xffffffff};
 if(!BootRt->GetVariable || !BootRt->SetVariable || !bs->HandleProtocol || !bs->LocateHandleBuffer ||
    !bs->FreePool || !bs->LoadImage || !bs->StartImage || !bs->UnloadImage)return EFI_UNSUPPORTED;
 EFI_STATUS s=BootTrace(1,EFI_SUCCESS);if(s!=EFI_SUCCESS)return s;
 EFI_LOADED_IMAGE_PROTOCOL *self=NULL;
 s=bs->HandleProtocol(image,&LoadedGuid,(VOID **)&self);
 if(s!=EFI_SUCCESS || !self || !self->LoadOptions || self->LoadOptionsSize!=24)return BootFail(EFI_ACCESS_DENIED);
 UA_OPTIONS options;memcpy(&options,self->LoadOptions,24);Trace.session=options.session;
 if(options.magic!=UA_OPTIONS_MAGIC || options.version!=1 || options.size!=24 || !UaNonzeroGuid(&options.session))return BootFail(EFI_ACCESS_DENIED);
 IR_PART source={0},target={0};s=IrFind(bs,&source,&target);
 if(s!=EFI_SUCCESS || self->DeviceHandle!=source.handle)return BootFail(EFI_ACCESS_DENIED);
 s=BootOwnEntry(&options);if(s!=EFI_SUCCESS)return BootFail(s);
 s=BootTrace(2,EFI_SUCCESS);if(s!=EFI_SUCCESS)return BootFail(s);
 UA_BANK bank;s=BootRead(BankName,&UaVendor,7,&bank,96);
 if(s!=EFI_SUCCESS || !UaBankValid(&bank) || memcmp(&bank.session,&options.session,16))return BootFail(EFI_ACCESS_DENIED);
 Trace.used=bank.used;
 UA_BANK prior;s=BootRead(PriorGuardName,&UaVendor,6,&prior,96);
 if(s!=EFI_NOT_FOUND)return BootFail(s==EFI_SUCCESS?EFI_ALREADY_STARTED:s);
 if(!bank.enabled || bank.used>=UA_MAX || bank.outcome==UA_FAILED)return BootFail(EFI_ACCESS_DENIED);
 /* The queued entry is consumed by firmware before this app starts. Queue
  * the following boot BEFORE the original app can spend/start its engine.
  * On the seventh attempt leave no next retry; healthy Windows may renew. */
 s=BootQueue(bank.used+1<UA_MAX);if(s!=EFI_SUCCESS)return BootFail(s);
 s=BootTrace(4,EFI_SUCCESS);if(s!=EFI_SUCCESS)return BootFail(s);
 static UINT8 path[4096];UINTN at=source.bytes-4,size=4+sizeof(EngineFile);
 if(at>sizeof(path)-size-4)return BootFail(EFI_BAD_BUFFER_SIZE);
 memcpy(path,source.path,at);EFI_DEVICE_PATH_PROTOCOL file={4,4,{(UINT8)size,(UINT8)(size>>8)}};
 memcpy(path+at,&file,4);at+=4;memcpy(path+at,BootEnginePath,sizeof(EngineFile));at+=sizeof(EngineFile);
 EFI_DEVICE_PATH_PROTOCOL end={0x7f,0xff,{4,0}};memcpy(path+at,&end,4);
 EFI_HANDLE child=NULL;s=bs->LoadImage(FALSE,image,(VOID *)path,NULL,0,&child);
 if(s!=EFI_SUCCESS || !child || child==image){if(child && child!=image)bs->UnloadImage(child);return BootFail(EFI_LOAD_ERROR);}
 EFI_LOADED_IMAGE_PROTOCOL *loaded=NULL;s=bs->HandleProtocol(child,&LoadedGuid,(VOID **)&loaded);
 if(s!=EFI_SUCCESS || !loaded || loaded->DeviceHandle!=source.handle){bs->UnloadImage(child);return BootFail(EFI_SECURITY_VIOLATION);}
 loaded->LoadOptions=&options;loaded->LoadOptionsSize=24;
 s=BootTrace(6,EFI_SUCCESS);if(s!=EFI_SUCCESS){bs->UnloadImage(child);return BootFail(s);}
 s=bs->StartImage(child,NULL,NULL);Trace.child_status=s;bs->UnloadImage(child);
 return BootFail(s); /* A real Windows handoff does not return. */
}
