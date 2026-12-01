// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
/* Real logger/assets/SHA; every EFI filesystem/pool callback is a host mock. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app_io.c"
#include "../observer/root_bridge.c"
#include "captured_tail.h"
GU_PLATFORM Gu;GU_ASSET GuAssets[5];
static EFI_BOOT_SERVICES Bs;static EFI_SYSTEM_TABLE St;static EFI_LOADED_IMAGE_PROTOCOL Loaded;
static EFI_SIMPLE_FILE_SYSTEM_PROTOCOL Fs;
static EFI_FILE_PROTOCOL RootFile,ParentFile,RunFile,LogFile,ReadbackFile,AssetFile[5];
static EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL Console;static UINT8 Path[128];
static UINT8 *AssetBytes[5];static UINTN Position[5],Allocations,Checks,ConsoleCalls,Closes,LogWrites;
static UINT8 Disk[GU_LOG_CAPACITY+1],Big[GU_LOG_CAPACITY];
static UINTN DiskSize,WriterPos,ReaderPos,WriterReads,ReaderReads,Reopens,HistoryCount;
typedef struct {const UINT8 *source;UINTN offset,bytes;} HISTORY;
static HISTORY History[8192];
static BOOLEAN Created,WriterClosed,ReaderClosed,Injected,DescribeFail;
static unsigned Mode;
enum {OK,NO_USB,SHORT_LOG,LOG_FLUSH,BAD_INFO,SHORT_ASSET,BAD_HASH,FILE_CLOSE,
 FINAL_FLUSH,EXISTING_LOG,CONSOLE_ERROR,USB_CLASS,USB_WWID,MALFORMED_PATH,
 SILENT_TAIL,SILENT_PREFIX,AFTER_POOL_RELEASE,ON_REPORT_CLOSE,REOPEN_FAIL,REOPEN_NULL,
 SHORT_READ,READ_ERROR,EXTRA_DATA,BAD_LOG_SIZE,SEEK_ERROR,EOF_READ_ERROR,READ_CLOSE_ERROR,
 PARENT_CLOSE_ERROR,ROOT_CLOSE_ERROR,WRITE_MUTATES_SOURCE,DEFERRED_WRITE,DEFERRED_MUTATION,
 LOST_LOG,NO_SET_POSITION,REENTRANT_WRITE,POST_SEAL_WRITE,CORRUPT_REOPEN_ONLY,READ_TOO_MUCH,
 NO_READBACK_READ,DESCRIBE_CONSOLE_ERROR,CASE_COUNT};
#define CHECK(v) do{Checks++;if(!(v)){fprintf(stderr,"IO mode %u line %d: %s\n",Mode,__LINE__,#v);exit(1);}}while(0)
static BOOLEAN RunCollision;
BOOLEAN UaSourceAllowed(EFI_SYSTEM_TABLE *t,EFI_HANDLE h){CHECK(t==&St && h==(VOID *)2);return Mode!=NO_USB && Mode!=MALFORMED_PATH;}
const CHAR16 *UaRunName(VOID){return L"R0123456789abcdef";}
static BOOLEAN Wide(const CHAR16 *a,const CHAR16 *b){while(*a && *a==*b){a++;b++;}return *a==*b;}
VOID *GuAlloc(size_t n){VOID *p=calloc(1,n);if(p)Allocations++;return p;}
VOID GuFree(VOID *p){if(p){CHECK(Allocations>0);Allocations--;free(p);
 if(Mode==AFTER_POOL_RELEASE && Frozen && !Injected){CHECK(DiskSize>86);Disk[DiskSize-1]^=1;Injected=TRUE;}}}
BOOLEAN GuSafeToReturn(VOID){return TRUE;}
static EFI_STATUS EFIAPI Say(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *c,CHAR16 *p){
 CHECK(c==&Console);UINTN n=0;while(p[n]){CHECK(n<127);n++;}ConsoleCalls++;
 return Mode==CONSOLE_ERROR || DescribeFail?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Handle(EFI_HANDLE h,EFI_GUID *g,VOID **p){
 EFI_GUID loaded=EFI_LOADED_IMAGE_PROTOCOL_GUID,fs=EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID,path=EFI_DEVICE_PATH_PROTOCOL_GUID;*p=NULL;
 if(h==(VOID *)1 && !memcmp(g,&loaded,sizeof(*g)))*p=&Loaded;
 else if(h==(VOID *)2 && !memcmp(g,&fs,sizeof(*g)))*p=&Fs;
 else if(h==(VOID *)2 && !memcmp(g,&path,sizeof(*g)))*p=&Path;
 return *p?EFI_SUCCESS:EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI WriteFile(EFI_FILE_PROTOCOL *f,UINTN *n,VOID *p){
 CHECK(f==&LogFile && !WriterClosed && p && *n && WriterPos+*n<=GU_LOG_CAPACITY);
 LogWrites++;
 CHECK(HistoryCount<8192);History[HistoryCount++]=(HISTORY){p,WriterPos,*n};
 if(Mode==SHORT_LOG)(*n)--;
 if(Mode!=DEFERRED_WRITE && Mode!=DEFERRED_MUTATION)memcpy(Disk+WriterPos,p,*n);
 if(Mode==SILENT_TAIL && *n==86 && !memcmp(p,"UR3 final-pre-close",19))memcpy(Disk+WriterPos,CapturedTail,86);
 if(Mode==WRITE_MUTATES_SOURCE && !Injected){((UINT8 *)p)[0]^=1;Injected=TRUE;}
 if(Mode==REENTRANT_WRITE && !Injected){Injected=TRUE;GuLogText("nested\n");}
 WriterPos+=*n;if(WriterPos>DiskSize)DiskSize=WriterPos;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI FlushFile(EFI_FILE_PROTOCOL *f){
 CHECK(f==&LogFile && !WriterClosed);
 if(Mode==DEFERRED_WRITE || Mode==DEFERRED_MUTATION)for(UINTN i=0;i<HistoryCount;i++){
  memcpy(Disk+History[i].offset,History[i].source,History[i].bytes);
  if(Mode==DEFERRED_MUTATION && Frozen && !Injected){((UINT8 *)History[i].source)[0]^=1;Injected=TRUE;}
 }
 if(Mode==SILENT_PREFIX && Frozen && !Injected){Disk[17]^=1;Injected=TRUE;}
 if(Mode==EXTRA_DATA && Frozen && !Injected){Disk[DiskSize++]='X';Injected=TRUE;}
 return Mode==LOG_FLUSH || Mode==FINAL_FLUSH?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI CloseFile(EFI_FILE_PROTOCOL *f){
 Closes++;
 if(f==&LogFile){CHECK(!WriterClosed);WriterClosed=TRUE;
  if(Mode==ON_REPORT_CLOSE){CHECK(DiskSize>0);Disk[DiskSize-1]^=1;}
  if(Mode==FILE_CLOSE)return EFI_DEVICE_ERROR;
 }
 if(f==&ReadbackFile){CHECK(!ReaderClosed);ReaderClosed=TRUE;if(Mode==READ_CLOSE_ERROR)return EFI_DEVICE_ERROR;}
 if((Mode==PARENT_CLOSE_ERROR && f==&ParentFile) || (Mode==ROOT_CLOSE_ERROR && f==&RootFile))return EFI_DEVICE_ERROR;
 return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Info(EFI_FILE_PROTOCOL *f,EFI_GUID *g,UINTN *n,VOID *p){
 (void)g;CHECK(*n>=SIZE_OF_EFI_FILE_INFO);memset(p,0,*n);EFI_FILE_INFO *info=p;
 info->Size=SIZE_OF_EFI_FILE_INFO;*n=SIZE_OF_EFI_FILE_INFO;
 if(f==&ParentFile || f==&RunFile)info->Attribute=EFI_FILE_DIRECTORY;
 for(UINTN i=0;i<5;i++)if(f==&AssetFile[i])info->FileSize=Specs[i].size;
 if(f==&LogFile || f==&ReadbackFile)info->FileSize=Mode==EXTRA_DATA?LogBytes:DiskSize;
 if(Mode==BAD_LOG_SIZE && (f==&LogFile || f==&ReadbackFile))info->FileSize++;
 if(Mode==BAD_INFO)*n=0;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Seek(EFI_FILE_PROTOCOL *f,UINT64 p){
 CHECK((f==&LogFile && !WriterClosed) || (f==&ReadbackFile && !ReaderClosed));CHECK(p==0);
 if(Mode==SEEK_ERROR)return EFI_DEVICE_ERROR;
 if(f==&LogFile)WriterPos=0;else ReaderPos=0;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ReadFile(EFI_FILE_PROTOCOL *f,UINTN *n,VOID *p){
 if(f==&LogFile || f==&ReadbackFile){
  CHECK((f==&LogFile && !WriterClosed) || (f==&ReadbackFile && !ReaderClosed));
  UINTN *pos=f==&LogFile?&WriterPos:&ReaderPos;
  if(f==&LogFile)WriterReads++;else ReaderReads++;
  if(Mode==READ_ERROR)return EFI_DEVICE_ERROR;
  if(Mode==EOF_READ_ERROR && *pos==DiskSize)return EFI_DEVICE_ERROR;
  UINTN want=*n;if(*n>DiskSize-*pos)*n=DiskSize-*pos;
  memcpy(p,Disk+*pos,*n);
  if(Mode==CORRUPT_REOPEN_ONLY && f==&ReadbackFile && *n)((UINT8 *)p)[0]^=1;
  *pos+=*n;
  if(Mode==SHORT_READ && *n)(*n)--;
  if(Mode==READ_TOO_MUCH && *n==want)(*n)++;
  return EFI_SUCCESS;
 }
 UINTN i=0;while(i<5 && f!=&AssetFile[i])i++;CHECK(i<5 && Position[i]+*n<=Specs[i].size);
 if(Mode==SHORT_ASSET && !i)(*n)--;memcpy(p,AssetBytes[i]+Position[i],*n);
 if(Mode==BAD_HASH && !i && !Position[i] && *n)((UINT8 *)p)[0]^=1;
 Position[i]+=*n;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI OpenFile(EFI_FILE_PROTOCOL *f,EFI_FILE_PROTOCOL **out,CHAR16 *name,UINT64 access,UINT64 attrs){
 *out=NULL;
 if(f==&RootFile){CHECK(Wide(name,GU_LOG_DIRECTORY) && !attrs);*out=&ParentFile;return EFI_SUCCESS;}
 if(f==&ParentFile){
  if(name[0]==L'R'){CHECK(Wide(name,UaRunName()));if(!(access&EFI_FILE_MODE_CREATE)){if(RunCollision){*out=&RunFile;return EFI_SUCCESS;}return EFI_NOT_FOUND;}CHECK(attrs==EFI_FILE_DIRECTORY);*out=&RunFile;return EFI_SUCCESS;}
  for(UINTN i=0;i<5;i++)if(Wide(name,Specs[i].file)){*out=&AssetFile[i];return EFI_SUCCESS;}
 }
 if(f==&RunFile){
  CHECK(Wide(name,GU_LOG_FILENAME) && !attrs);
  if(access&EFI_FILE_MODE_CREATE){CHECK(!Created);Created=TRUE;*out=&LogFile;return EFI_SUCCESS;}
  if(!Created){if(Mode!=EXISTING_LOG)return EFI_NOT_FOUND;*out=&LogFile;return EFI_SUCCESS;}
  CHECK(WriterClosed && access==EFI_FILE_MODE_READ);Reopens++;
  if(Mode==REOPEN_FAIL)return EFI_DEVICE_ERROR;if(Mode==REOPEN_NULL)return EFI_SUCCESS;if(Mode==LOST_LOG)return EFI_NOT_FOUND;
  *out=&ReadbackFile;return EFI_SUCCESS;
 }
 return EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI OpenVolume(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *f,EFI_FILE_PROTOCOL **p){CHECK(f==&Fs);*p=&RootFile;return EFI_SUCCESS;}
static void Setup(void){
 Bs=(EFI_BOOT_SERVICES){.HandleProtocol=Handle};Console=(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL){.OutputString=Say};
 St=(EFI_SYSTEM_TABLE){.BootServices=&Bs,.ConOut=&Console};Loaded.DeviceHandle=(VOID *)2;Fs.OpenVolume=OpenVolume;
 memset(Path,0,sizeof(Path));UINTN pathSize=sizeof(USB_DEVICE_PATH);UINT8 subtype=MSG_USB_DP;
 if(Mode==USB_CLASS){pathSize=sizeof(USB_CLASS_DEVICE_PATH);subtype=MSG_USB_CLASS_DP;}
 if(Mode==USB_WWID){pathSize=sizeof(USB_WWID_DEVICE_PATH)+2;subtype=MSG_USB_WWID_DP;}
 if(Mode==NO_USB)subtype=MSG_MAC_ADDR_DP;
 Path[0]=MESSAGING_DEVICE_PATH;Path[1]=subtype;Path[2]=(UINT8)pathSize;
 EFI_DEVICE_PATH_PROTOCOL *end=(VOID *)(Path+pathSize);*end=(EFI_DEVICE_PATH_PROTOCOL){END_DEVICE_PATH_TYPE,END_ENTIRE_DEVICE_PATH_SUBTYPE,{4,0}};
 if(Mode==MALFORMED_PATH)Path[2]=3;
 EFI_FILE_PROTOCOL file={.Open=OpenFile,.Close=CloseFile,.Write=WriteFile,.Read=ReadFile,.GetInfo=Info,.Flush=FlushFile,.SetPosition=Seek};
 RootFile=ParentFile=RunFile=LogFile=ReadbackFile=file;ReadbackFile.Write=NULL;ReadbackFile.Flush=NULL;
 for(UINTN i=0;i<5;i++)AssetFile[i]=file;
 if(Mode==NO_SET_POSITION)LogFile.SetPosition=NULL;if(Mode==NO_READBACK_READ)ReadbackFile.Read=NULL;
 memset(Position,0,sizeof(Position));memset(&Gu,0,sizeof(Gu));Gu.bs=&Bs;
 Closes=ConsoleCalls=LogWrites=DiskSize=WriterPos=ReaderPos=WriterReads=ReaderReads=Reopens=HistoryCount=0;
 Created=WriterClosed=ReaderClosed=Injected=DescribeFail=RunCollision=FALSE;GuIoSetQuiet(FALSE);
}
int main(int argc,char **argv){
 CHECK(argc==2);
 for(UINTN i=0;i<5;i++){
  char path[4096],name[128];UINTN j=0;while(Specs[i].file[j]){name[j]=(char)Specs[i].file[j];j++;}name[j]=0;
  for(UINTN k=0;k<j;k++)if(name[k]=='\\')name[k]='/';
  CHECK(snprintf(path,sizeof(path),"%s/%s",argv[1],name+7)>0);
  FILE *file=fopen(path,"rb");CHECK(file);AssetBytes[i]=malloc(Specs[i].size);CHECK(AssetBytes[i]);
  CHECK(fread(AssetBytes[i],1,Specs[i].size,file)==Specs[i].size && fgetc(file)==EOF);fclose(file);
 }
 for(Mode=0;Mode<CASE_COUNT;Mode++){
  Setup();unsigned requested=Mode;
  if(Mode==FILE_CLOSE || Mode==FINAL_FLUSH)Mode=OK;
  EFI_STATUS opened=GuIoOpen((VOID *)1,&St),assets=EFI_SUCCESS;
  BOOLEAN entryFail=requested==NO_USB || requested==SHORT_LOG || requested==LOG_FLUSH || requested==BAD_INFO || requested==EXISTING_LOG ||
    requested==CONSOLE_ERROR || requested==MALFORMED_PATH || requested==WRITE_MUTATES_SOURCE || requested==REENTRANT_WRITE || requested==NO_SET_POSITION;
  if(entryFail)CHECK(opened!=EFI_SUCCESS);else CHECK(opened==EFI_SUCCESS);
  if(opened==EFI_SUCCESS){
   if(requested<14)assets=GuLoadAssets();
   else {GuAssets[0].firmware.data=GuAlloc(1024);CHECK(GuAssets[0].firmware.data);}
   if(requested==SHORT_ASSET || requested==BAD_HASH)CHECK(assets!=EFI_SUCCESS);else CHECK(assets==EFI_SUCCESS);
   Gu.armed=FALSE;
   GuLog("UR3 final-pre-close status=%#llx attempted=%u engine=%d cleanup=%u; final file checks remain\n",0ULL,1U,0,1U);
   GuIoSeal();
   if(requested==POST_SEAL_WRITE){UINTN oldBytes=LogBytes,oldWrites=LogWrites;GuLogText("late write\n");CHECK(LogBytes==oldBytes && LogWrites==oldWrites);}
  }
  GuReleaseAssets();CHECK(!Allocations);Mode=requested;
  EFI_STATUS closed=GuIoClose();GU_IO_PROOF proof;GuIoGetProof(&proof);
  BOOLEAN good=requested==OK || requested==SHORT_ASSET || requested==BAD_HASH || requested==USB_CLASS || requested==USB_WWID || requested==DEFERRED_WRITE || requested==DESCRIBE_CONSOLE_ERROR;
  if(good)CHECK(closed==EFI_SUCCESS && GuIoVerified() && WriterReads && ReaderReads && Reopens==1 && proof.confirmed);
  else CHECK(!GuIoVerified());
  if(!entryFail && !good)CHECK(closed!=EFI_SUCCESS);
  if(requested==AFTER_POOL_RELEASE)CHECK(proof.pre_release==EFI_SUCCESS && proof.before_close!=EFI_SUCCESS);
  if(requested==ON_REPORT_CLOSE || requested==CORRUPT_REOPEN_ONLY)CHECK(proof.pre_release==EFI_SUCCESS && proof.before_close==EFI_SUCCESS && proof.reopened!=EFI_SUCCESS);
  if(requested==SILENT_TAIL)CHECK(proof.first_bad==LogBytes-86);
  if(requested==SILENT_PREFIX)CHECK(proof.first_bad==17);
  UINTN before=Closes;CHECK(GuIoClose()==closed && Closes==before);
  if(requested==DESCRIBE_CONSOLE_ERROR){DescribeFail=TRUE;GuIoDescribe();CHECK(!GuIoVerified() && GuIoClose()!=EFI_SUCCESS);}
 }
 Mode=OK;Setup();CHECK(GuIoOpen((VOID *)1,&St)==EFI_SUCCESS);
 CHECK(GuIoOpen((VOID *)1,&St)==EFI_ALREADY_STARTED);
 UINTN start=LogBytes;
 CHECK(RbText(GuIoFile(),"observer-value=")==EFI_SUCCESS && RbField(GuIoFile(),"0x",0x123456789ULL)==EFI_SUCCESS && RbText(GuIoFile(),"\r\n")==EFI_SUCCESS);
 CHECK(LogBytes>start && !memcmp(ExpectedLog+start,"observer-value=0x0000000123456789\r\n",35));
 UINTN n=0;CHECK(GuIoFile()->Write(GuIoFile(),&n,Big)==EFI_SUCCESS);
 memset(Big,'x',sizeof(Big));n=GU_LOG_CAPACITY-LogBytes;
 CHECK(GuIoFile()->Write(GuIoFile(),&n,Big)==EFI_SUCCESS && LogBytes==GU_LOG_CAPACITY);
 CHECK(GuIoSeal()==EFI_SUCCESS && GuIoClose()==EFI_SUCCESS && GuIoVerified());
 Setup();CHECK(GuIoOpen((VOID *)1,&St)==EFI_SUCCESS);UINTN before=LogBytes;n=GU_LOG_CAPACITY;
 CHECK(GuIoFile()->Write(GuIoFile(),&n,Big)!=EFI_SUCCESS && LogBytes==before);CHECK(GuIoClose()!=EFI_SUCCESS && !GuIoVerified());
 Setup();CHECK(GuIoOpen((VOID *)1,&St)==EFI_SUCCESS);
 for(UINTN n=0;n<=300;n++){char text[301];memset(text,'a',n);text[n]=0;if(n>125)text[125]='\n';GuConsole(text);CHECK(GuLogReady());}
 GuIoSetQuiet(TRUE);CHECK(!GuLogReady());GuIoSetQuiet(FALSE);CHECK(GuIoClose()==EFI_SUCCESS && GuIoVerified());
 Setup();RunCollision=TRUE;CHECK(GuIoOpen((VOID *)1,&St)==EFI_ALREADY_STARTED && !LogWrites);GuIoClose();
 for(UINTN i=0;i<5;i++)free(AssetBytes[i]);
 printf("UR4 automatic IO/journal/close-reopen: %zu checks / %u cases / 301 console and capacity boundaries PASS.\n",Checks,CASE_COUNT);return 0;
}
