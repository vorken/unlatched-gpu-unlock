// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#include "app_io.h"
#include "compat/compat.h"
#include "boot_source.h"
#include "format.h"
#include "sha256.h"
#ifdef GU_AUTO_BUILD
#include "auto_policy.h"
#endif
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
static EFI_GUID LoadedGuid = EFI_LOADED_IMAGE_PROTOCOL_GUID,
                FsGuid = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID, InfoGuid = EFI_FILE_INFO_ID;
static EFI_SYSTEM_TABLE *Table;
static EFI_FILE_PROTOCOL *Root, *Parent, *Run, *Report;
static BOOLEAN LogFault, Quiet;
static EFI_FILE_PROTOCOL LogProxy;
/* Expected bytes are never handed to firmware. Submitted slices are stable
 * until all handles have closed; no stack or freed-pool source is retained. */
static UINT8 ExpectedLog[GU_LOG_CAPACITY],SubmittedLog[GU_LOG_CAPACITY],ReadScratch[4096];
static UINTN LogBytes;
static BOOLEAN Frozen,HadReport,CloseDone,IoBusy;
static EFI_STATUS SealResult,CloseResult;
static GU_IO_PROOF Proof;
static VOID LogError(VOID);
static BOOLEAN BuffersMatch(VOID) {
  for(UINTN i=0;i<LogBytes;i++)if(ExpectedLog[i]!=SubmittedLog[i]){
    if(Proof.first_bad==(UINTN)-1)Proof.first_bad=i;return FALSE;
  }
  return TRUE;
}
static VOID KeepFirst(EFI_STATUS *result,EFI_STATUS status) {
  if(*result==EFI_SUCCESS && status!=EFI_SUCCESS)*result=status;
}
static EFI_STATUS EFIAPI JournalWrite(EFI_FILE_PROTOCOL *self,UINTN *size,VOID *data) {
  if(self!=&LogProxy || !size || (!data && *size) || !Report || !Report->Write || Frozen || IoBusy || LogFault || Quiet){
    LogError();return EFI_ACCESS_DENIED;
  }
  UINTN n=*size;
  if(n>GU_LOG_CAPACITY-LogBytes){LogError();return EFI_VOLUME_FULL;}
  const UINT8 *p=data;
  for(UINTN i=0;i<n;i++)if(p[i]!=9 && p[i]!=10 && p[i]!=13 && (p[i]<32 || p[i]>126)){
    LogError();return EFI_COMPROMISED_DATA;
  }
  if(!n)return EFI_SUCCESS;
  UINTN offset=LogBytes;
  memcpy(ExpectedLog+offset,data,n);memcpy(SubmittedLog+offset,data,n);LogBytes+=n;
  IoBusy=TRUE;UINTN written=n;
  EFI_STATUS status=Report->Write(Report,&written,SubmittedLog+offset);IoBusy=FALSE;*size=written;
  if(status!=EFI_SUCCESS || written!=n || memcmp(ExpectedLog+offset,SubmittedLog+offset,n)){
    if(status==EFI_SUCCESS)status=EFI_COMPROMISED_DATA;LogError();
  }
  return status;
}
static EFI_STATUS EFIAPI JournalFlush(EFI_FILE_PROTOCOL *self) {
  if(self!=&LogProxy || !Report || !Report->Flush || IoBusy){LogError();return EFI_ACCESS_DENIED;}
  IoBusy=TRUE;EFI_STATUS status=Report->Flush(Report);IoBusy=FALSE;
  if(status!=EFI_SUCCESS){LogError();return status;}
  return EFI_SUCCESS;
}
VOID GuIoSetQuiet(BOOLEAN quiet) { Quiet = quiet; }
typedef struct {
  const char *name;
  CHAR16 *file;
  UINTN size;
  const char *hash;
} ASSET_SPEC;
static const ASSET_SPEC Specs[] = {
    {"gpu-unlock/610.43.03/booter_load_ga102.bin", L"ASSETS\\booter_load_ga102.bin", 61256,
     "056cbc064a888f80717726c54d7f64fcd68044d123870c95a74f37f4975dcaa4"},
    {"gpu-unlock/610.43.03/v67-ga102-610.43.03.bin", L"ASSETS\\v67-ga102-610.43.03.bin", 64000,
     "2a0aa1f86d0b6afff5214d641d87d46dc98ef06ed908ff05d0ddbad5ffb7e197"},
    {"gpu-unlock/610.43.03/gsp_ga10x.bin", L"ASSETS\\gsp_ga10x.bin", 84277400,
     "572373620a37418f24dc16b5031c39338778c3257e48e8408de9a57291b24f3a"},
    {"gpu-unlock/610.43.03/gsp_boot_ga102.bin", L"ASSETS\\gsp_boot_ga102.bin", 24576,
     "3df651acb174fd5f5561a1996965b192f50c5d763168446ed0d4ead19d895768"},
    {"gpu-unlock/610.43.03/gsp_boot_desc_ga102.bin", L"ASSETS\\gsp_boot_desc_ga102.bin", 84,
     "cc5a3fc1f4c47f2fe107b1b68f0176d8a448e6dec84b575e5560ccef5262bf15"}};
static VOID LogError(VOID) {
  LogFault = TRUE;
  if(CloseDone){if(CloseResult==EFI_SUCCESS)CloseResult=EFI_DEVICE_ERROR;Proof.confirmed=FALSE;}
  if (Gu.armed) Gu.fault = TRUE;
}
VOID GuConsole(const char *Text) {
#ifdef GU_GOP_EXPERIMENT
  (void)Text;
  LogError();
#else
  if (!Table || !Table->ConOut || !Table->ConOut->OutputString) {
    LogError();
    return;
  }
  while (*Text) {
    CHAR16 line[128];
    UINTN n = 0;
    while (*Text && n < 126) {
      if (*Text == '\n') line[n++] = '\r';
      line[n++] = (UINT8)*Text++;
    }
    line[n] = 0;
    if (EFI_ERROR(Table->ConOut->OutputString(Table->ConOut, line))) {
      LogError();
      return;
    }
  }
#endif
}
VOID GuLogText(const char *Text) {
  if (Quiet) return;
#ifndef GU_GOP_EXPERIMENT
  GuConsole(Text);
#endif
  if (!Report || LogFault) {
    LogError();
    return;
  }
  UINTN expected=strlen(Text),written=expected;
  EFI_STATUS status=JournalWrite(&LogProxy,&written,(VOID *)Text);
  if(status!=EFI_SUCCESS || written!=expected || JournalFlush(&LogProxy)!=EFI_SUCCESS)LogError();
}
VOID GuLog(const char *Format, ...) {
  if (Quiet) return;
  char text[1024];
  va_list args;
  va_start(args, Format);
  size_t n = GuFormatV(text, sizeof(text), Format, args);
  va_end(args);
  if (n >= sizeof(text)) {
    LogError();
    GuConsole("Log format or length error.\n");
    return;
  }
  GuLogText(text);
}
BOOLEAN GuLogReady(VOID) { return Report && !Quiet && !LogFault && !Frozen && !CloseDone; }
EFI_FILE_PROTOCOL *GuIoFile(VOID) { return Report && !Frozen ? &LogProxy : NULL; }
static BOOLEAN UsbPath(EFI_HANDLE Handle) { return GuBootSourceAllowed(Table, Handle); }
static EFI_STATUS Metadata(EFI_FILE_PROTOCOL *File, BOOLEAN Directory, UINTN Expected) {
  union {
    EFI_FILE_INFO info;
    UINT8 bytes[512];
  } data;
  UINTN n = sizeof(data);
  EFI_STATUS status = File->GetInfo(File, &InfoGuid, &n, &data);
  if (EFI_ERROR(status)) return status;
  if (n < SIZE_OF_EFI_FILE_INFO || n > sizeof(data) || data.info.Size > n ||
      data.info.Size < SIZE_OF_EFI_FILE_INFO ||
      !!(data.info.Attribute & EFI_FILE_DIRECTORY) != !!Directory ||
      (!Directory && data.info.FileSize != Expected))
    return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static EFI_STATUS IoOpen(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St, BOOLEAN Shared, UINTN Selected) {
  if(Root || Parent || Run || Report || IoBusy)return EFI_ALREADY_STARTED;
  Table = St;
  Root = Parent = Run = Report = NULL;
  LogFault=Frozen=HadReport=CloseDone=IoBusy=FALSE;LogBytes=0;
  SealResult=CloseResult=EFI_SUCCESS;memset(&Proof,0,sizeof(Proof));Proof.first_bad=(UINTN)-1;
  Proof.pre_release=Proof.before_close=Proof.reopened=Proof.close=EFI_NOT_READY;
  LogProxy=(EFI_FILE_PROTOCOL){.Write=JournalWrite,.Flush=JournalFlush};
  memset(GuAssets, 0, sizeof(GuAssets));
  if (Shared && !Quiet && Selected >= 100) return EFI_INVALID_PARAMETER;
  EFI_LOADED_IMAGE_PROTOCOL *loaded = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = NULL;
  EFI_STATUS status = Table->BootServices->HandleProtocol(Image, &LoadedGuid, (VOID **)&loaded);
  if (EFI_ERROR(status) || !loaded || !UsbPath(loaded->DeviceHandle)) return EFI_UNSUPPORTED;
  status = Table->BootServices->HandleProtocol(loaded->DeviceHandle, &FsGuid, (VOID **)&fs);
  if (EFI_ERROR(status) || !fs) return EFI_UNSUPPORTED;
  status = fs->OpenVolume(fs, &Root);
  if (EFI_ERROR(status) || !Root) return EFI_DEVICE_ERROR;
  status = Root->Open(Root, &Parent, GU_LOG_DIRECTORY, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  if (EFI_ERROR(status) || !Parent) return EFI_NOT_FOUND;
  status = Metadata(Parent, TRUE, 0);
  if (EFI_ERROR(status)) return status;
  if (Quiet) return EFI_SUCCESS;
  for (UINTN slot = Shared ? Selected : 0; slot < (Shared ? Selected + 1 : 100); slot++) {
#ifdef GU_AUTO_BUILD
    const CHAR16 *autoName=UaRunName();
    if(!autoName || Shared || slot)return EFI_ACCESS_DENIED;
    CHAR16 name[18];memcpy(name,autoName,sizeof(name));
#else
    CHAR16 name[] = L"RUN00";
    name[3] = (CHAR16)('0' + slot / 10);
    name[4] = (CHAR16)('0' + slot % 10);
#endif
    EFI_FILE_PROTOCOL *existing = NULL;
    status =
        Parent->Open(Parent, &existing, name,
                     Shared ? (EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE) : EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR(status)) {
      if (!existing) return EFI_DEVICE_ERROR;
      if (Shared)
        Run = existing;
      else {
        if (EFI_ERROR(existing->Close(existing))) return EFI_DEVICE_ERROR;
#ifdef GU_AUTO_BUILD
        return EFI_ALREADY_STARTED;
#else
        continue;
#endif
      }
    } else {
      if (status != EFI_NOT_FOUND || Shared) return status;
      status = Parent->Open(Parent, &Run, name,
                            EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                            EFI_FILE_DIRECTORY);
      if (EFI_ERROR(status) || !Run) return EFI_DEVICE_ERROR;
    }
    existing = NULL;
    status = Metadata(Run, TRUE, 0);
    if (EFI_ERROR(status)) return status;
    status = Run->Open(Run, &existing, GU_LOG_FILENAME, EFI_FILE_MODE_READ, 0);
    if (!EFI_ERROR(status)) {
      if (existing) existing->Close(existing);
      return EFI_ALREADY_STARTED;
    }
    if (status != EFI_NOT_FOUND) return status;
    status = Run->Open(Run, &Report, GU_LOG_FILENAME,
                       EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
    if (EFI_ERROR(status) || !Report) return EFI_DEVICE_ERROR;
    HadReport=TRUE;
    if(!Report->Write || !Report->Flush || !Report->Close || !Report->GetInfo || !Report->Read || !Report->SetPosition){
      LogError();return EFI_UNSUPPORTED;
    }
#ifdef GU_LOG_ONLY_BUILD
    GuLog("UR3 LOGGING-ONLY diagnostic; no GPU unlock or DMA.\nRUN%02u\n",(unsigned)slot);
#else
#ifdef GU_AUTO_BUILD
    GuLogText("GA104 internal UR4 automatic entry; durable budget required before GPU preparation.\n");
#else
    GuLog("RTX GA10x UEFI unlock experiment\nRUN%02u\nBus Master protocol state checks; hardware "
          "fix unproven; one manual attempt per launch.\n",
          (unsigned)slot);
#endif
    GuLogText("PIO readback is not an execution gate. This path does not independently verify TCM "
              "contents; FWSEC scratch/WPR results are required.\n");
#endif
    return GuLogReady() ? EFI_SUCCESS : EFI_DEVICE_ERROR;
  }
  return EFI_VOLUME_FULL;
}
EFI_STATUS GuIoOpen(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) { return IoOpen(Image, St, FALSE, 0); }
EFI_STATUS GuIoOpenRun(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St, UINTN Slot) {
  return IoOpen(Image, St, TRUE, Slot);
}
EFI_STATUS GuLoadAssets(VOID) {
  for (UINTN i = 0; i < 5; i++) {
    EFI_FILE_PROTOCOL *file = NULL;
    const ASSET_SPEC *spec = &Specs[i];
    EFI_STATUS status = Parent->Open(Parent, &file, spec->file, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(status) || !file) return EFI_NOT_FOUND;
    status = Metadata(file, FALSE, spec->size);
    UINT8 *data = NULL;
    if (!EFI_ERROR(status)) {
      data = GuAlloc(spec->size);
      if (!data) status = EFI_OUT_OF_RESOURCES;
    }
    for (UINTN done = 0; !EFI_ERROR(status) && done < spec->size;) {
      UINTN n = spec->size - done;
      if (n > 1048576) n = 1048576;
      UINTN want = n;
      status = file->Read(file, &n, data + done);
      if (!EFI_ERROR(status) && n != want) status = EFI_END_OF_FILE;
      done += n;
    }
    EFI_STATUS closed = file->Close(file);
    if (!EFI_ERROR(status)) status = closed;
    if (!EFI_ERROR(status) && !GuHashMatches(data, spec->size, spec->hash)) status = EFI_CRC_ERROR;
    if (EFI_ERROR(status)) {
      GuFree(data);
      return status;
    }
    GuAssets[i].name = spec->name;
    GuAssets[i].firmware.data = data;
    GuAssets[i].firmware.size = spec->size;
    GuLog("asset verified: %s bytes=%zu sha256=%s\n", spec->name, (size_t)spec->size, spec->hash);
    if (!GuLogReady()) return EFI_DEVICE_ERROR;
  }
  return EFI_SUCCESS;
}
VOID GuReleaseAssets(VOID) {
  if (!GuSafeToReturn()) return;
  for (UINTN i = 0; i < 5; i++) {
    GuFree((VOID *)GuAssets[i].firmware.data);
    memset(&GuAssets[i], 0, sizeof(GuAssets[i]));
  }
}

static BOOLEAN FrozenExpectedMatches(VOID) {
  UINT8 digest[32];GuSha256(ExpectedLog,LogBytes,digest);
  return Proof.bytes==LogBytes && !memcmp(digest,Proof.digest,32) && BuffersMatch();
}
static EFI_STATUS VerifyFile(EFI_FILE_PROTOCOL *file) {
  if(!file || !file->GetInfo || !file->SetPosition || !file->Read)return EFI_UNSUPPORTED;
  if(!FrozenExpectedMatches())return EFI_COMPROMISED_DATA;
  EFI_STATUS status=Metadata(file,FALSE,LogBytes);if(status!=EFI_SUCCESS)return status;
  status=file->SetPosition(file,0);if(status!=EFI_SUCCESS)return status;
  for(UINTN offset=0;offset<LogBytes;) {
    UINTN want=LogBytes-offset;if(want>sizeof(ReadScratch))want=sizeof(ReadScratch);
    UINTN n=want;status=file->Read(file,&n,ReadScratch);
    if(status!=EFI_SUCCESS || n!=want){
      if(Proof.first_bad==(UINTN)-1)Proof.first_bad=offset;
      return status==EFI_SUCCESS?EFI_END_OF_FILE:status;
    }
    for(UINTN i=0;i<want;i++)if(ReadScratch[i]!=ExpectedLog[offset+i]){
      if(Proof.first_bad==(UINTN)-1)Proof.first_bad=offset+i;
      return EFI_COMPROMISED_DATA;
    }
    offset+=want;
  }
  UINTN n=1;status=file->Read(file,&n,ReadScratch);
  if(status!=EFI_SUCCESS || n){
    if(Proof.first_bad==(UINTN)-1)Proof.first_bad=LogBytes;
    return status==EFI_SUCCESS?EFI_COMPROMISED_DATA:status;
  }
  return FrozenExpectedMatches()?EFI_SUCCESS:EFI_COMPROMISED_DATA;
}
static EFI_STATUS FlushAndVerify(VOID) {
  if(!Report || !Report->Flush)return EFI_NOT_READY;
  EFI_STATUS result=Report->Flush(Report);
  KeepFirst(&result,VerifyFile(Report));return result;
}
EFI_STATUS GuIoSeal(VOID) {
  if(Frozen)return SealResult;
  Frozen=TRUE;Proof.sealed=TRUE;Proof.bytes=LogBytes;GuSha256(ExpectedLog,LogBytes,Proof.digest);
  SealResult=LogFault?EFI_DEVICE_ERROR:EFI_SUCCESS;
  if(!HadReport)KeepFirst(&SealResult,EFI_NOT_READY);
  Proof.pre_release=FlushAndVerify();KeepFirst(&SealResult,Proof.pre_release);
  if(!FrozenExpectedMatches())KeepFirst(&SealResult,EFI_COMPROMISED_DATA);
  if(SealResult!=EFI_SUCCESS)LogError();
  return SealResult;
}
EFI_STATUS GuIoClose(VOID) {
  if(CloseDone)return CloseResult;
  EFI_STATUS result=EFI_SUCCESS,closed=EFI_SUCCESS;
  if(HadReport)KeepFirst(&result,GuIoSeal());
  if(Report) {
    Proof.before_close=FlushAndVerify();KeepFirst(&result,Proof.before_close);
    EFI_FILE_PROTOCOL *file=Report;Report=NULL;
    EFI_STATUS status=file->Close?file->Close(file):EFI_UNSUPPORTED;
    KeepFirst(&closed,status);KeepFirst(&result,status);
  }
  if(HadReport) {
    EFI_FILE_PROTOCOL *readback=NULL;
    EFI_STATUS status=Run && Run->Open?Run->Open(Run,&readback,GU_LOG_FILENAME,EFI_FILE_MODE_READ,0):EFI_UNSUPPORTED;
    if(status==EFI_SUCCESS) {
      if(!readback)status=EFI_DEVICE_ERROR;
      else {
        status=VerifyFile(readback);
        EFI_STATUS ended=readback->Close?readback->Close(readback):EFI_UNSUPPORTED;
        KeepFirst(&closed,ended);KeepFirst(&status,ended);
      }
    }
    Proof.reopened=status;KeepFirst(&result,status);
  }
  EFI_FILE_PROTOCOL **files[]={&Run,&Parent,&Root};
  for(UINTN i=0;i<3;i++)if(*files[i]) {
    EFI_FILE_PROTOCOL *file=*files[i];*files[i]=NULL;
    EFI_STATUS status=file->Close?file->Close(file):EFI_UNSUPPORTED;
    KeepFirst(&closed,status);KeepFirst(&result,status);
  }
  Proof.close=closed;
  if(HadReport && !FrozenExpectedMatches())KeepFirst(&result,EFI_COMPROMISED_DATA);
  if(LogFault)KeepFirst(&result,EFI_DEVICE_ERROR);
  CloseResult=result;CloseDone=TRUE;
  Proof.confirmed=HadReport && Frozen && !LogFault && result==EFI_SUCCESS &&
    Proof.pre_release==EFI_SUCCESS && Proof.before_close==EFI_SUCCESS && Proof.reopened==EFI_SUCCESS && Proof.close==EFI_SUCCESS;
  if(result!=EFI_SUCCESS)LogError();
  return result;
}
BOOLEAN GuIoVerified(VOID) {
  if(!CloseDone || !Proof.confirmed || LogFault)return FALSE;
  if(!FrozenExpectedMatches()){LogError();return FALSE;}return TRUE;
}
VOID GuIoGetProof(GU_IO_PROOF *proof) {if(proof){*proof=Proof;proof->confirmed=GuIoVerified();}}
static VOID ConsoleFormat(const char *format,...) {
  char text[384];va_list args;va_start(args,format);
  size_t n=GuFormatV(text,sizeof(text),format,args);va_end(args);
  if(n>=sizeof(text)){LogError();return;}GuConsole(text);
}
VOID GuIoDescribe(VOID) {
  char hex[65];for(UINTN i=0;i<32;i++){hex[2*i]="0123456789abcdef"[Proof.digest[i]>>4];hex[2*i+1]="0123456789abcdef"[Proof.digest[i]&15];}hex[64]=0;
  ConsoleFormat("UR3 expected log bytes=%zu SHA256=%s\n",(size_t)Proof.bytes,hex);
  ConsoleFormat("UR3 readback pre-release=%#llx pre-close=%#llx reopened=%#llx close=%#llx confirmed=%u\n",
    (unsigned long long)Proof.pre_release,(unsigned long long)Proof.before_close,(unsigned long long)Proof.reopened,(unsigned long long)Proof.close,GuIoVerified());
  if(Proof.first_bad!=(UINTN)-1)ConsoleFormat("UR3 first differing/read-failure offset=%zu\n",(size_t)Proof.first_bad);
  GuConsole("Keep this screen. Compare the later Windows copy's exact length and SHA256. Firmware readback alone is not media durability.\n");
}
