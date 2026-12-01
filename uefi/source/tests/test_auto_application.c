// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <setjmp.h>
#include "../app.c"
#define CHECK(v) do{Checks++;if(!(v)){fprintf(stderr,"auto app mode%u line%d: %s\n",Mode,__LINE__,#v);exit(1);}}while(0)
enum{OK,EXHAUSTED,ROUTE_FAIL,GUARD_CLEAR_FAIL,OPEN_FAIL,WATCHDOG_FAIL,DISCOVER_FAIL,ASSET_FAIL,
 CONSUME_FAIL,CONSUME_SPENT_FAIL,PREPARE_FAIL,ENGINE_FAIL,CLEAN_FAIL,SEAL_FAIL,CLOSE_FAIL,VERIFY_FAIL,COMPLETE_FAIL,HANDOFF_FAIL,COUNT};
GU_PLATFORM Gu;static EFI_BOOT_SERVICES Bs;static EFI_SYSTEM_TABLE St;static EFI_PCI_IO_PROTOCOL Pci;
static unsigned Mode,Checks,Prepared,Engine,Finished,Sealed,Released,Closed,Completed,Started,Consumed,Handoff,Returned;
static BOOLEAN Spent,Unsafe;static jmp_buf Escape;
VOID GuInit(EFI_BOOT_SERVICES *b,EFI_PCI_IO_PROTOCOL *p){memset(&Gu,0,sizeof(Gu));Gu.bs=b;Gu.pci=p;}
EFI_PCI_IO_PROTOCOL *GuRootView(VOID){return &Pci;}
BOOLEAN GuRootDisplay(VOID){return TRUE;}
EFI_STATUS UaRouteOpen(EFI_HANDLE image,EFI_SYSTEM_TABLE *s,UA_OPTIONS *o){CHECK(image==(VOID *)1 && s==&St);(void)o;return Mode==ROUTE_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
EFI_STATUS UaOpen(EFI_SYSTEM_TABLE *s,const UA_OPTIONS *o){(void)o;CHECK(s==&St);return Mode==EXHAUSTED || Mode==GUARD_CLEAR_FAIL?EFI_ACCESS_DENIED:EFI_SUCCESS;}
BOOLEAN UaGuardUnsafe(VOID){return Mode==GUARD_CLEAR_FAIL;}
EFI_STATUS UaConsume(VOID){Consumed++;if(Mode==CONSUME_FAIL)return EFI_DEVICE_ERROR;Spent=TRUE;return Mode==CONSUME_SPENT_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
BOOLEAN UaWasSpent(VOID){return Spent;}
EFI_STATUS UaComplete(BOOLEAN success,INT32 engine,UINT32 flags,UINT32 flrs,BOOLEAN clean,UINTN bytes,const UINT8 *digest){
 (void)bytes;(void)digest;Completed++;CHECK(Spent && Sealed==1 && Closed==1);
 if(Mode==CLEAN_FAIL)CHECK(!clean && flags==0 && Gu.armed);else CHECK(clean && !Gu.armed);
 if(Mode==OK || Mode==COMPLETE_FAIL || Mode==HANDOFF_FAIL){CHECK(success && engine==0 && flags==31 && flrs==1);}else CHECK(!success);
 return Mode==COMPLETE_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
EFI_STATUS UaHandoff(VOID){Handoff++;CHECK(Completed==1);return Mode==HANDOFF_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
EFI_STATUS UaDisarm(VOID){CHECK(!Spent && !Gu.armed);return EFI_SUCCESS;}
VOID UaReturned(EFI_STATUS s){CHECK(s==EFI_ABORTED);Returned++;}
EFI_STATUS UaRouteStart(VOID){Started++;CHECK(!Unsafe && !Gu.armed);return EFI_ABORTED;}
EFI_STATUS GuIoOpen(EFI_HANDLE i,EFI_SYSTEM_TABLE *s){CHECK(i==(VOID *)1 && s==&St);return Mode==OPEN_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
EFI_FILE_PROTOCOL *GuIoFile(VOID){return (VOID *)4;}
EFI_STATUS GuRootDiscover(EFI_HANDLE i,EFI_SYSTEM_TABLE *s,EFI_FILE_PROTOCOL *f){CHECK(i==(VOID *)1 && s==&St && f==(VOID *)4 && !Spent);return Mode==DISCOVER_FAIL?EFI_UNSUPPORTED:EFI_SUCCESS;}
EFI_STATUS GuLoadAssets(VOID){CHECK(!Spent);return Mode==ASSET_FAIL?EFI_CRC_ERROR:EFI_SUCCESS;}
EFI_STATUS GuRootPrepare(VOID){Prepared++;CHECK(Spent && Consumed==1 && Gu.armed);return Mode==PREPARE_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
EFI_STATUS GuRootFinish(VOID){Finished++;return Mode==CLEAN_FAIL?EFI_ACCESS_DENIED:EFI_SUCCESS;}
BOOLEAN GuRootClean(VOID){return Mode!=CLEAN_FAIL;}
VOID GuReleaseAssets(VOID){CHECK(Sealed && !Unsafe && !Gu.armed);Released++;}
EFI_STATUS GuIoSeal(VOID){Sealed++;return Mode==SEAL_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
EFI_STATUS GuIoClose(VOID){Closed++;return Mode==CLOSE_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
BOOLEAN GuIoVerified(VOID){return Closed && Mode!=VERIFY_FAIL;}
VOID GuIoGetProof(GU_IO_PROOF *p){memset(p,0,sizeof(*p));}
VOID GuLogText(const char *s){(void)s;}VOID GuLog(const char *s,...){(void)s;}
VOID GuConsole(const char *s){(void)s;Unsafe=TRUE;}
int gpu_unlock_610_load_shared(struct pci_dev *d,struct gpu_unlock_610_shared *s){(void)d;(void)s;return 0;}
int gpu_unlock_610_unlock(struct pci_dev *d,const struct gpu_unlock_610_shared *s,bool debug){(void)d;(void)s;CHECK(!debug && Prepared==1 && Spent);Engine++;Gu.flrs=1;Gu.quiesced=TRUE;return Mode==ENGINE_FAIL?-5:0;}
void gpu_unlock_610_release_shared(struct gpu_unlock_610_shared *s){(void)s;}
static EFI_STATUS EFIAPI Watch(UINTN t,UINT64 c,UINTN n,CHAR16 *d){CHECK(!t && !c && !n && !d);return Mode==WATCHDOG_FAIL?EFI_DEVICE_ERROR:EFI_SUCCESS;}
static EFI_STATUS EFIAPI Stall(UINTN n){CHECK(n==1000000 && Unsafe);longjmp(Escape,1);}
int main(VOID){
 for(Mode=0;Mode<COUNT;Mode++){
  Prepared=Engine=Finished=Sealed=Released=Closed=Completed=Started=Consumed=Handoff=Returned=0;Spent=Unsafe=FALSE;
  Bs=(EFI_BOOT_SERVICES){.SetWatchdogTimer=Watch,.Stall=Stall};St=(EFI_SYSTEM_TABLE){.BootServices=&Bs};
  if(setjmp(Escape)==0){CHECK(efi_main((VOID *)1,&St)!=EFI_SUCCESS);CHECK(Mode!=CLEAN_FAIL && Mode!=GUARD_CLEAR_FAIL && Mode!=COMPLETE_FAIL && Mode!=HANDOFF_FAIL);}
  else CHECK(Mode==CLEAN_FAIL || Mode==GUARD_CLEAR_FAIL || Mode==COMPLETE_FAIL || Mode==HANDOFF_FAIL);
  CHECK(Engine<=1 && Prepared<=1 && Completed<=1 && Started<=1);
  if(Unsafe)CHECK(!Started);
  if(Mode==OK)CHECK(Engine==1 && Started==1 && Completed==1 && Returned==1);
  if(Mode>=EXHAUSTED && Mode<=CONSUME_SPENT_FAIL)CHECK(!Prepared && !Engine);
 }
 printf("UR4 app %u checks / %u cases PASS; hardware never precedes durable consume.\n",Checks,COUNT);return 0;
}
