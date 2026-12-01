// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
/* SPDX-License-Identifier: GPL-2.0-only
 * Preserved UR3 core, enrolled auto entry. */
#include "port.h"
#include "app_io.h"
#include "compat/compat.h"
#include "vendor/unlock_610.h"
#include "auto_policy.h"
#include "native_route.h"
static VOID HaltUnsafe(VOID){
 GuConsole("UR4 STOP: ownership/cleanup or boot-proof invalidation failed. Power off physically.\n");
 for(;;)Gu.bs->Stall(1000000);
}
EFI_STATUS EFIAPI efi_main(EFI_HANDLE image,EFI_SYSTEM_TABLE *table){
 if(!table || !table->BootServices)return EFI_UNSUPPORTED;
 GuInit(table->BootServices,GuRootView());Gu.image=image;
 Gu.bar_base=0xfb000000;Gu.bar_size=GU_BAR_SIZE;Gu.pm_cap=0x60;Gu.pcie_cap=0x78;Gu.pcie_version=2;Gu.display_check=GuRootDisplay;
 UA_OPTIONS options;EFI_STATUS status=UaRouteOpen(image,table,&options);
 if(status!=EFI_SUCCESS)return status;
 status=UaOpen(table,&options);
 if(UaGuardUnsafe())HaltUnsafe();
 if(status!=EFI_SUCCESS)return UaRouteStart();
 BOOLEAN opened=FALSE,discovered=FALSE,spent=FALSE,safe=TRUE;int engine=-1;
 status=GuIoOpen(image,table);opened=TRUE;
 if(status==EFI_SUCCESS){
  GuLogText("GA104 INTERNAL AUTOMATIC UNLOCK UR4-r2; one durable attempt per EFI boot, maximum seven before healthy acknowledgement.\n");
  status=Gu.bs->SetWatchdogTimer?Gu.bs->SetWatchdogTimer(0,0,0,NULL):EFI_UNSUPPORTED;
 }
 if(status==EFI_SUCCESS)status=GuRootDiscover(image,table,GuIoFile());
 if(status==EFI_SUCCESS){discovered=TRUE;Gu.owned=TRUE;Gu.display_ok=GuRootDisplay();status=GuLoadAssets();}
 if(status==EFI_SUCCESS){
  status=UaConsume();spent=UaWasSpent();
  if(status==EFI_SUCCESS){
   Gu.armed=TRUE;status=GuRootPrepare();
   if(status==EFI_SUCCESS){
    u64 mask=~0ULL;struct pci_dev dev={.dev={.dma_mask=&mask,.coherent_dma_mask=~0ULL},.vendor=0x10de,.device=0x249c,.current_state=PCI_D0,.pm_cap=0x60};
    struct gpu_unlock_610_shared shared={0};engine=gpu_unlock_610_load_shared(&dev,&shared);
    if(!engine)engine=gpu_unlock_610_unlock(&dev,&shared,false);
    if(shared.gsp)gpu_unlock_610_release_shared(&shared);
    GuLog("engine result=%d flrs=%u mmio_writes=%u live_suballocations=%u fault=%u retained=%u quiesced=%u\n",engine,Gu.flrs,Gu.mmio_writes,Gu.dma_count,Gu.fault,Gu.retained,Gu.quiesced);
    if(engine || Gu.fault || Gu.retained || !Gu.quiesced || Gu.flrs!=1)status=EFI_DEVICE_ERROR;
   }
  }
 }
 if(discovered){EFI_STATUS cleanup=GuRootFinish();GuLog("cleanup status=%#llx confirmed=%u\n",(unsigned long long)cleanup,GuRootClean());if(status==EFI_SUCCESS)status=cleanup;safe=GuRootClean();}
 if(safe)Gu.armed=FALSE;
 if(opened){
  GuLog("UR4 final status=%#llx spent=%u engine=%d cleanup=%u\n",(unsigned long long)status,spent,engine,safe);
  EFI_STATUS sealed=GuIoSeal();if(status==EFI_SUCCESS)status=sealed;
  if(safe)GuReleaseAssets();
  EFI_STATUS closed=GuIoClose();if(status==EFI_SUCCESS)status=closed;
  if(status==EFI_SUCCESS && (!GuIoVerified() || Gu.fault))status=EFI_DEVICE_ERROR;
 }
 if(!safe){
  /* Preserve retained ownership, but disable future attempts durably before
   * halting when the firmware variable store is still available. */
  if(spent)UaComplete(FALSE,engine,0,Gu.flrs,FALSE,0,NULL);
  HaltUnsafe();
 }
 if(UaGuardUnsafe())HaltUnsafe();
 if(!spent && status!=EFI_SUCCESS){
  /* A setup/asset/recording failure is a configuration failure, not an
   * invitation to keep retrying the same unspent log on future boots. */
  if(UaDisarm()!=EFI_SUCCESS || UaGuardUnsafe())HaltUnsafe();
 }
 if(spent){
  GU_IO_PROOF proof={0};GuIoGetProof(&proof);
  BOOLEAN success=status==EFI_SUCCESS && engine==0 && Gu.flrs==1 && Gu.quiesced && !Gu.fault && !Gu.retained && !Gu.dma_count && safe && GuIoVerified();
  UINT32 flags=success?UA_FLAGS_SUCCESS:(safe?2U:0U);
  EFI_STATUS written=UaComplete(success,engine,flags,Gu.flrs,safe,proof.bytes,proof.digest);
  if(written!=EFI_SUCCESS || UaGuardUnsafe())HaltUnsafe();
  if(UaHandoff()!=EFI_SUCCESS)HaltUnsafe();
 }
 EFI_STATUS returned=UaRouteStart();if(spent)UaReturned(returned);return returned;
}
