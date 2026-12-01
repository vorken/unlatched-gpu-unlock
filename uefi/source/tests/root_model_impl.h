// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
/* SPDX-License-Identifier: GPL-2.0-only
 * All platform operations are mocks. */
static EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL ModelRoot;
static EDKII_IOMMU_PROTOCOL ModelIommu;
static EFI_SYSTEM_TABLE ModelSystem;
static EFI_RUNTIME_SERVICES ModelRuntime;
static EFI_PCI_IO_PROTOCOL ModelAudioPci;
static EFI_GRAPHICS_OUTPUT_PROTOCOL ModelGop;
static EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE ModelMode;
static EFI_GRAPHICS_OUTPUT_MODE_INFORMATION ModelGopInfo;
static UINT32 ModelBridge[64],ModelAudio[64];
static UINT8 ModelGlobals[0x60],ModelToken[GU_BANK_COUNT][0x48];
static UINT64 ModelDtes[0x102][4] __attribute__((aligned(4096)));
static UINT64 ModelUpper[3][512] __attribute__((aligned(4096)));
static UINT64 ModelLeaves[128][512] __attribute__((aligned(4096)));
static UINTN ModelGrants,ModelRevokes,ModelPrivateReads,ModelAllocated;
static UINT64 ModelLarge[512] __attribute__((aligned(4096)));
static UINTN ModelFailPrivate;
static int ModelFault;
static UINT64 RbLe(const UINT8 *p,UINTN n) { UINT64 v=0;for(UINTN i=0;i<n;i++)v|=(UINT64)p[i]<<(8*i);return v; }
static void ModelPut(UINT8 *p,UINT64 v,UINTN n) {for(UINTN i=0;i<n;i++)p[i]=(UINT8)(v>>(8*i));}
static BOOLEAN DpRange(UINT64 at,UINT64 n) {return at>=4096 && n && at<0x800000000000ULL && n<=0x800000000000ULL-at;}
static BOOLEAN ModelContains(UINT64 at,UINTN n,const VOID *p,UINTN bytes) {
  return at>=(UINTN)p && n<=bytes && at-(UINTN)p<=bytes-n;
}
static BOOLEAN DpRead(UINT64 at,VOID *out,UINTN n) {
  ModelPrivateReads++;
  if(ModelFailPrivate && ModelPrivateReads==ModelFailPrivate)return FALSE;
  if(!out || !n || n>4096)return FALSE;
  BOOLEAN allowed=ModelContains(at,n,ModelGlobals,sizeof(ModelGlobals)) || ModelContains(at,n,ModelToken,sizeof(ModelToken)) ||
    ModelContains(at,n,ModelDtes,sizeof(ModelDtes)) || ModelContains(at,n,ModelUpper,sizeof(ModelUpper)) ||
    ModelContains(at,n,ModelLeaves,sizeof(ModelLeaves)) || ModelContains(at,n,ModelLarge,sizeof(ModelLarge));
  if(!allowed)return FALSE;
  memcpy(out,(VOID *)(UINTN)at,n);return TRUE;
}
static BOOLEAN DpQword(UINT64 at,UINT64 *v) {return DpRead(at,v,8);}
static EFI_STATUS DpPciState(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,DP_PCI_STATE *p) {
  CHECK(r==&ModelRoot);memcpy(p->cfg[0],ModelBridge,256);memcpy(p->cfg[1],config,256);memcpy(p->cfg[2],ModelAudio,256);
  memset(p->pm,0,sizeof(p->pm));return config[4] || ModelAudio[1]?EFI_NOT_READY:EFI_SUCCESS;
}
static BOOLEAN DpPciSame(const DP_PCI_STATE *a,const DP_PCI_STATE *b) {
  return !memcmp(a->cfg,b->cfg,sizeof(a->cfg)) && !memcmp(a->pm,b->pm,sizeof(a->pm));
}
static EFI_STATUS DpPreamble(EFI_SYSTEM_TABLE *t,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL **r,EDKII_IOMMU_PROTOCOL **i) {
  CHECK(t==&ModelSystem);*r=&ModelRoot;*i=&ModelIommu;
  DpIommuBase=(UINTN)ModelGlobals-0x6968;
  DpInitialTables=(DP_IOMMU){.table=(UINTN)ModelDtes,.root=(UINTN)ModelUpper,.active=1};
  memcpy(DpInitialTables.dte,ModelDtes[0x100],32);memcpy(DpInitialTables.audio,ModelDtes[0x101],32);
  return DpPciState(*r,&DpInitialPci);
}
static EFI_STATUS EFIAPI ModelLocate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *g,VOID *key,UINTN *n,EFI_HANDLE **handles) {
  (void)type;(void)key;EFI_GUID pciGuid=EFI_PCI_IO_PROTOCOL_GUID;*n=1;
  EFI_STATUS s=allocate_pool(EfiLoaderData,sizeof(EFI_HANDLE),(VOID **)handles);
  if(s==EFI_SUCCESS)(*handles)[0]=!memcmp(g,&pciGuid,sizeof(*g))?(VOID *)0x66:(VOID *)0x55;return s;
}
static EFI_STATUS EFIAPI ModelHandle(EFI_HANDLE handle,EFI_GUID *g,VOID **out) {
  (void)g;*out=NULL;
  if(handle==(VOID *)0x55){*out=&ModelGop;return EFI_SUCCESS;}
  if(handle==(VOID *)0x66){*out=&ModelAudioPci;return EFI_SUCCESS;}
  return EFI_NOT_FOUND;
}
static EFI_STATUS EFIAPI ModelLocation(EFI_PCI_IO_PROTOCOL *p,UINTN *s,UINTN *b,UINTN *d,UINTN *f) {
  CHECK(p==&ModelAudioPci);*s=0;*b=1;*d=0;*f=ModelFault==17?0:1;
  return ModelFault==18?EFI_DEVICE_ERROR:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ModelVariable(CHAR16 *name,EFI_GUID *g,UINT32 *a,UINTN *n,VOID *v) {
  (void)g;*a=7;
  if(name[0]==L'S' && name[1]==L'e' && name[2]==L't') {
    CHECK(*n==0x1a7);memset(v,0,*n);((UINT8 *)v)[0x1a4]=ModelFault==15?1:0;
    if(ModelFault==19)return EFI_NOT_FOUND;
    return EFI_SUCCESS;
  }
  CHECK(name[0]==L'S' && name[1]==L'e' && name[2]==L'c' && *n==1);
  *(UINT8 *)v=ModelFault==16?1:0;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ModelReadConfig(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH w,UINT64 at,UINTN n,VOID *v) {
  CHECK(r==&ModelRoot && w<=EfiPciWidthUint32);
  UINT32 o=(UINT32)(at&255);UINTN bytes=((UINTN)1<<w)*n;CHECK(o+bytes<=256);
  if((at&0xffffff00ULL)==0x00010100ULL) {memcpy(v,(UINT8 *)ModelBridge+o,bytes);return EFI_SUCCESS;}
  CHECK((at&0xffffff00ULL)==0x01000000ULL);
  if(n==1)return read_config(&pci,(EFI_PCI_IO_PROTOCOL_WIDTH)w,o,n,v);
  quiet_check();memcpy(v,config+o,bytes);return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ModelWriteConfig(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH w,UINT64 at,UINTN n,VOID *v) {
  CHECK(r==&ModelRoot && n==1);UINT32 o=(UINT32)(at&255);
  if((at&0xffffff00ULL)==0x00010100ULL) {
    CHECK(w==EfiPciWidthUint16 && o==4 && (*(UINT16 *)v==3 || *(UINT16 *)v==7));
    CHECK(!(config[4]&4));ModelBridge[1]=(*(UINT16 *)v);return EFI_SUCCESS;
  }
  CHECK((at&0xffffff00ULL)==0x01000000ULL);
  if(o==4 && (*(UINT16 *)v&4))CHECK((ModelBridge[1]&0xffff)==7 && ModelGrants==GU_BANK_COUNT);
  EFI_STATUS s=write_config(&pci,(EFI_PCI_IO_PROTOCOL_WIDTH)w,o,n,v);
  fake.pci_attributes=UrAttributes(*(UINT16 *)(config+4));return s;
}
static EFI_STATUS EFIAPI ModelReadMemory(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH w,UINT64 at,UINTN n,VOID *v) {
  CHECK(r==&ModelRoot && at>=0xfb000000ULL);return read_memory(&pci,(EFI_PCI_IO_PROTOCOL_WIDTH)w,0,at-0xfb000000ULL,n,v);
}
static EFI_STATUS EFIAPI ModelWriteMemory(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH w,UINT64 at,UINTN n,VOID *v) {
  CHECK(r==&ModelRoot && at>=0xfb000000ULL);
  UINT64 o=at-0xfb000000ULL;
  CHECK(((config[4]&6)==6 && ModelBridge[1]==7) || (fake.flrs==1 && o==SEC2+0x3c0 && config[4]==2 && ModelBridge[1]==3));
  return write_memory(&pci,(EFI_PCI_IO_PROTOCOL_WIDTH)w,0,o,n,v);
}
static EFI_STATUS EFIAPI ModelAllocate(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_ALLOCATE_TYPE t,EFI_MEMORY_TYPE m,UINTN pages,VOID **cpu,UINT64 a) {
  CHECK(r==&ModelRoot);ModelAllocated++;
  if(ModelFault==21 && ModelAllocated==8){*cpu=NULL;return EFI_OUT_OF_RESOURCES;}
  return allocate_buffer(&pci,t,m,pages,cpu,a);
}
static EFI_STATUS EFIAPI ModelFree(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,UINTN pages,VOID *cpu) {
  CHECK(r==&ModelRoot);if(ModelFault==14)return EFI_DEVICE_ERROR;return free_buffer(&pci,pages,cpu);
}
static EFI_STATUS EFIAPI ModelMap(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_OPERATION op,VOID *cpu,UINTN *n,EFI_PHYSICAL_ADDRESS *dma,VOID **token) {
  CHECK(r==&ModelRoot && op==EfiPciOperationBusMasterCommonBuffer);
  if(ModelFault==22 && fake.maps==7){*token=NULL;return EFI_OUT_OF_RESOURCES;}
  UINTN requested=*n,ordinal=fake.maps;
  EFI_STATUS s=map_buffer(&pci,EfiPciIoOperationBusMasterCommonBuffer,cpu,n,dma,token);if(s!=EFI_SUCCESS)return s;
  CHECK(ordinal<GU_BANK_COUNT);UINT8 *raw=ModelToken[ordinal];UINTN pages=(requested+4095)/4096;
  UINTN gran=pages<512?4096:2097152;
  UINTN offset=(UINTN)cpu&(gran-1),mapped=(requested+offset+gran-1)/gran*gran;
  if(pages>=512){*dma=0x40000000ULL+offset;buffers[ordinal].dma=*dma;}
  /* Deliberately non-adjacent IOVAs; same physical allocator gives only 4K alignment. */
  fake.next_dma=(*dma+requested+0x3fffffULL)&~0x1fffffULL;
  ModelPut(raw,0x50414d41,4);ModelPut(raw+0x18,2,4);ModelPut(raw+0x20,requested,8);
  ModelPut(raw+0x28,mapped/4096,8);ModelPut(raw+0x30,(UINTN)cpu,8);ModelPut(raw+0x38,*dma-offset,8);*token=raw;
  if(pages<512)for(UINTN p=0;p<pages;p++) {
    UINT64 iova=*dma+p*4096ULL;UINTN directory=(UINTN)(iova>>21),leaf=(UINTN)((iova>>12)&511);
    CHECK(directory<128);ModelUpper[2][directory]=(UINTN)ModelLeaves[directory]|1ULL|(1ULL<<9)|(3ULL<<61);
    ModelLeaves[directory][leaf]=((UINTN)cpu+p*4096ULL)|1ULL;
  } else {
    ModelUpper[1][1]=(UINTN)ModelLarge|1ULL|(2ULL<<9)|(3ULL<<61);
    for(UINTN p=0;p<mapped/2097152;p++)ModelLarge[p]=(((UINTN)cpu&~0x1fffffULL)+p*2097152)|1ULL;
  }
  if(fake.mode==MAP_PARTIAL)*n/=2;
  if(ModelFault==2)return EFI_DEVICE_ERROR;
  if(ModelFault==3)raw[0]^=1;
  if(ModelFault==12)*dma=0xfffff000;
  if(ModelFault==24 && ordinal==8){*token=ModelToken[0];}
  if(ModelFault==25 && ordinal==8){*dma=buffers[0].dma;ModelPut(raw+0x38,*dma,8);}
  return EFI_SUCCESS;
}
static UINTN ModelOrdinal(VOID *token) {
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(token==ModelToken[m])return m;
  CHECK(FALSE);return 0;
}
static EFI_STATUS EFIAPI ModelUnmap(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r,VOID *token) {
  CHECK(r==&ModelRoot);UINTN m=ModelOrdinal(token);
  EFI_STATUS s=unmap_buffer(&pci,&buffers[m]);if(s!=EFI_SUCCESS)return s;
  if(ModelFault!=9 || m!=GU_BANK_COUNT-1)for(UINTN p=0;p<buffers[m].bytes/4096;p++) {
    UINT64 iova=buffers[m].dma+p*4096ULL;ModelLeaves[iova>>21][(iova>>12)&511]=0;
  }
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ModelAttribute(EDKII_IOMMU_PROTOCOL *im,EFI_HANDLE image,VOID *token,UINT64 access) {
  CHECK(im==&ModelIommu && image==(VOID *)0x77 && (access==0 || access==3));UINTN m=ModelOrdinal(token);
  if(access)CHECK(!ModelFailPrivate || ModelPrivateReads<ModelFailPrivate);
  if(access)ModelGrants++;else ModelRevokes++;
  UINT64 dma=RbLe(ModelToken[m]+0x38,8);UINTN pages=RbLe(ModelToken[m]+0x20,8)/4096;
  for(UINTN p=0;p<pages;p++) {
    UINT64 iova=dma+p*4096ULL;UINT64 *leaf=&ModelLeaves[iova>>21][(iova>>12)&511];
    if((ModelFault==5 && access==3) || (ModelFault==8 && access==0))continue;
    if(ModelFault==23 && access==3 && m==7 && p>10)continue;
    *leaf=(*leaf&~(3ULL<<61))|(access<<61);
  }
  if(ModelFault==6 && access)ModelLeaves[1][0]=0x101;
  if(ModelFault==4 && access)return EFI_DEVICE_ERROR;
  if(ModelFault==7 && !access)return EFI_DEVICE_ERROR;
  if(ModelFault==23 && access==3 && m==7)return EFI_DEVICE_ERROR;
  return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI ModelFlush(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r) {CHECK(r==&ModelRoot);return flush(&pci);}
static VOID ModelSetup(enum scenario scenario,int fault) {
  setup(scenario);ModelFault=fault;ModelGrants=ModelRevokes=ModelPrivateReads=ModelFailPrivate=ModelAllocated=0;
  memset(ModelBridge,0,sizeof(ModelBridge));memset(ModelAudio,0,sizeof(ModelAudio));memset(ModelGlobals,0,sizeof(ModelGlobals));
  memset(ModelLarge,0,sizeof(ModelLarge));memset(ModelUpper,0,sizeof(ModelUpper));memset(ModelLeaves,0,sizeof(ModelLeaves));memset(ModelDtes,0,sizeof(ModelDtes));memset(ModelToken,0,sizeof(ModelToken));
  ModelUpper[0][0]=(UINTN)ModelUpper[1]|1ULL|(3ULL<<9)|(3ULL<<61);
  ModelUpper[1][0]=(UINTN)ModelUpper[2]|1ULL|(2ULL<<9)|(3ULL<<61);
  ModelDtes[0x100][0]=(UINTN)ModelUpper|3ULL|(4ULL<<9)|(3ULL<<61);ModelDtes[0x101][0]=ModelDtes[0x100][0];
  ModelPut(ModelGlobals+0x10,(UINTN)ModelDtes,8);ModelPut(ModelGlobals+0x30,(UINTN)ModelUpper,8);ModelGlobals[0x58]=1;
  ModelBridge[0]=0x16331022;ModelBridge[1]=3;ModelBridge[6]=0x00010100;ModelBridge[8]=0xfc00fb00;
  ModelAudio[0]=0x228b10de;
  *(UINT32 *)(config+0)=GU_BOARD_ID;*(UINT16 *)(config+4)=0;*(UINT32 *)(config+8)=0x030000a1;
  *(UINT32 *)(config+0x10)=0xfb000000;*(UINT32 *)(config+0x2c)=GU_BOARD_SUBSYSTEM;
  *(UINT16 *)(config+0x60)=0x6801;*(UINT16 *)(config+0x64)=0;*(UINT16 *)(config+0x78)=0xb410;
  *(UINT32 *)(config+0x7c)=0x10000000;*(UINT16 *)(config+0x80)=0;
  /* Deliberately straddle partial first/last leaf tables: foreign siblings
   * within the pages we snapshot must remain byte-exact. */
  fake.next_dma=0x201000;fake.pci_attributes=0;
  bs.LocateHandleBuffer=ModelLocate;bs.HandleProtocol=ModelHandle;
  ModelGopInfo.HorizontalResolution=2560;ModelGopInfo.VerticalResolution=1440;
  ModelMode=(EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE){.Info=&ModelGopInfo,.SizeOfInfo=sizeof(ModelGopInfo),.FrameBufferBase=0xfc10000000ULL,.FrameBufferSize=0xe10000};ModelGop.Mode=&ModelMode;
  ModelSystem.BootServices=&bs;
  ModelRuntime.GetVariable=ModelVariable;ModelSystem.RuntimeServices=&ModelRuntime;
  ModelAudioPci.GetLocation=ModelLocation;
  ModelRoot=(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL){.Pci={ModelReadConfig,ModelWriteConfig},.Mem={ModelReadMemory,ModelWriteMemory},
    .AllocateBuffer=ModelAllocate,.FreeBuffer=ModelFree,.Map=ModelMap,.Unmap=ModelUnmap,.Flush=ModelFlush};
  ModelIommu=(EDKII_IOMMU_PROTOCOL){.SetAttribute=ModelAttribute};
  GuInit(&bs,GuRootView());Gu.bar_base=0xfb000000;Gu.bar_size=GU_BAR_SIZE;Gu.pcie_cap=0x78;Gu.pcie_version=2;Gu.pm_cap=0x60;
  Gu.owned=Gu.armed=Gu.display_ok=TRUE;Gu.display_check=GuRootDisplay;Gu.image=(VOID *)0x77;
  CHECK(GuRootDiscover(Gu.image,&ModelSystem,(VOID *)0x99)==EFI_SUCCESS);
  if(scenario==DISPLAY_CHANGED)ModelGopInfo.HorizontalResolution=1920;
}
static void ModelRunEngine(enum scenario mode) {
  ModelSetup(mode,0);EFI_STATUS prepared=GuRootPrepare();int result=-1;
  if(prepared==EFI_SUCCESS) {
    UINT64 mask=~0ULL;
    struct pci_dev dev={.dev={.dma_mask=&mask,.coherent_dma_mask=~0ULL},.vendor=0x10de,.device=0x249c,.pm_cap=0x60,.current_state=PCI_D0,.refs=1};
    struct gpu_unlock_610_shared shared={0};CHECK(!gpu_unlock_610_load_shared(&dev,&shared));
    result=gpu_unlock_610_unlock(&dev,&shared,false);gpu_unlock_610_release_shared(&shared);
  }
  EFI_STATUS finished=GuRootFinish();
  BOOLEAN expected=mode==SUCCESS || mode==FWSEC_RUNNING || mode==PIO_UNAVAILABLE;
  if(expected) {
    CHECK(prepared==EFI_SUCCESS && !result && finished==EFI_SUCCESS && GuRootClean());
    CHECK(Gu.quiesced && !Gu.fault && !Gu.retained && !Gu.dma_count);
    CHECK(fake.gsp_starts==1 && fake.sec2_starts==1 && fake.flrs==1 && fake.radix_bytes==0x5053000);
    CHECK(registers[SS0/4]==0x88888888 && registers[SS1/4]==8);
    CHECK(fake.maps==GU_BANK_COUNT && fake.unmaps==GU_BANK_COUNT && fake.frees==GU_BANK_COUNT && ModelGrants==GU_BANK_COUNT && ModelRevokes==GU_BANK_COUNT);
    CHECK(!fake.live_buffers && !fake.live_maps && !fake.pool_live && config[4]==0 && ModelBridge[1]==3);
  } else {
    CHECK(prepared!=EFI_SUCCESS || result || finished!=EFI_SUCCESS);
    if(Gu.started && !Gu.quiesced)CHECK(!GuRootClean() && !fake.frees && !fake.unmaps);
    CHECK(fake.gsp_starts<=1 && fake.sec2_starts<=1 && fake.flrs<=1);
  }
  printf("UR2 full-engine root model %s: engine=%d prepared=%llx cleanup=%llx clean=%u suballocations=%zu maps=%zu PASS\n",
    case_names[mode],result,(unsigned long long)prepared,(unsigned long long)finished,GuRootClean(),UrSlots,fake.maps);
  dispose_host_fixture();
}
int main(int argc,char **argv) {
  setvbuf(stdout,NULL,_IONBF,0);CHECK(argc==3);load_fixture_assets(argv[1],argv[2]);
  for(int mode=SUCCESS;mode<SCENARIO_COUNT;mode++)ModelRunEngine((enum scenario)mode);
  for(int fault=2;fault<=14;fault++) {
    if(fault==10 || fault==11 || fault==13)continue;
    ModelSetup(SUCCESS,fault);EFI_STATUS prepared=GuRootPrepare();
    if(fault==7 || fault==8 || fault==9 || fault==14)CHECK(prepared==EFI_SUCCESS);
    else CHECK(prepared!=EFI_SUCCESS);
    EFI_STATUS finished=GuRootFinish();
    CHECK(!fake.mmio_writes && !fake.gsp_starts && !fake.sec2_starts);
    if(fault==4 || fault==5)CHECK(finished==EFI_SUCCESS && GuRootClean());
    else CHECK(finished!=EFI_SUCCESS && !GuRootClean() && !fake.frees);
    printf("UR2 permission/lifetime fault %d: prepared=%llx cleanup=%llx PASS\n",fault,(unsigned long long)prepared,(unsigned long long)finished);
    dispose_host_fixture();
  }
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  CHECK(GuRootPrepare()==EFI_ALREADY_STARTED && fake.maps==GU_BANK_COUNT && fake.live_buffers==GU_BANK_COUNT);
  VOID *p;UINT64 d;CHECK(GuArenaAllocate(4097,&p,&d)==EFI_SUCCESS);
  CHECK(GuArenaFreeExact(p,d,4096)!=EFI_SUCCESS && Gu.retained && Gu.dma_count==1);
  CHECK(GuRootFinish()!=EFI_SUCCESS && !fake.unmaps && !fake.frees);dispose_host_fixture();
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  for(UINTN i=0;i<GU_ARENA_BYTES/4096;i++)CHECK(GuArenaAllocate(4096,&p,&d)==EFI_SUCCESS && !(d&4095));
  CHECK(GuArenaAllocate(1,&p,&d)==EFI_OUT_OF_RESOURCES && !p && !d);
  for(UINTN i=0;i<UrSlots;i++)CHECK(GuArenaFreeExact((UINT8 *)UrBank[UrSlot[i].offset/GU_BANK_BYTES].cpu+UrSlot[i].offset%GU_BANK_BYTES,UrBank[UrSlot[i].offset/GU_BANK_BYTES].dma+UrSlot[i].offset%GU_BANK_BYTES,4096)==EFI_SUCCESS);
  CHECK(GuRootFinish()==EFI_SUCCESS && GuRootClean());dispose_host_fixture();
  for(int fault=15;fault<=20;fault++) {
    ModelSetup(SUCCESS,0);ModelFault=fault;
    if(fault==20)ModelAudio[1]=4;
    CHECK(GuRootPrepare()!=EFI_SUCCESS && !fake.maps && !fake.live_buffers && !fake.pci_writes && !fake.mmio_writes);
    CHECK(GuRootFinish()!=EFI_SUCCESS || GuRootClean());
    printf("UR2 post-key policy/native-owner/audio refusal %d PASS\n",fault);
    dispose_host_fixture();
  }
  const UINTN fields[]={0,0x18,0x20,0x28,0x30,0x38};
  for(UINTN i=0;i<sizeof(fields)/sizeof(fields[0]);i++) {
    ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);ModelToken[0][fields[i]]^=1;
    CHECK(GuRootFinish()!=EFI_SUCCESS && !GuRootClean() && !fake.frees && !fake.unmaps);
    dispose_host_fixture();
  }
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  ModelDtes[0x101][1]^=1;
  CHECK(GuRootFinish()!=EFI_SUCCESS && !fake.frees && !fake.unmaps);dispose_host_fixture();
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);Gu.started=TRUE;
  CHECK(GuRootFinish()!=EFI_SUCCESS && !GuRootClean() && !fake.frees && !fake.unmaps);dispose_host_fixture();
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  UINT16 memory=2;CHECK(GuConfigWrite(EfiPciIoWidthUint16,4,&memory)==EFI_SUCCESS);
  ModelFault=17;CHECK(GuEnableMaster()!=EFI_SUCCESS && !(config[4]&4) && ModelBridge[1]==3);
  CHECK(GuRootFinish()==EFI_SUCCESS && GuRootClean() && !Gu.master_attributes_pending);dispose_host_fixture();
  puts("UR2 six token-field changes, DTE drift, unquiesced retention, late-owner refusal PASS.");
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);UINTN readCount=ModelPrivateReads;
  CHECK(GuRootFinish()==EFI_SUCCESS);dispose_host_fixture();
  const UINTN failures[]={1,2,3,4,64,1024,readCount/2,readCount-1,readCount};
  for(UINTN i=0;i<sizeof(failures)/sizeof(failures[0]);i++) {
    ModelSetup(SUCCESS,0);ModelFailPrivate=failures[i];
    CHECK(GuRootPrepare()!=EFI_SUCCESS && ModelGrants<=GU_BANK_COUNT && !fake.mmio_writes && !fake.gsp_starts);
    EFI_STATUS finished=GuRootFinish();CHECK(finished!=EFI_SUCCESS || GuRootClean());dispose_host_fixture();
  }
  for(UINTN i=1;i<=6;i++) {
    ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);ModelFailPrivate=ModelPrivateReads+i;
    CHECK(GuRootFinish()!=EFI_SUCCESS && !GuRootClean() && !fake.frees);dispose_host_fixture();
  }
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  ModelUpper[0][0]=(UINTN)ModelUpper|1ULL|(3ULL<<9)|(3ULL<<61);
  CHECK(UrTablesCheck()!=EFI_SUCCESS && GuRootFinish()!=EFI_SUCCESS && !fake.frees);dispose_host_fixture();
  printf("UR2 private-read failures: 9 admission + 6 cleanup boundaries; cycle refusal PASS (baseline %zu reads).\n",readCount);
  /* Audit regressions: these production guards formerly had no killing test. */
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  CHECK(GuConfigWrite(EfiPciIoWidthUint16,4,&memory)==EFI_SUCCESS && GuEnableMaster()==EFI_SUCCESS);
  ModelDtes[0x101][2]^=1;UINTN writes=fake.mmio_writes;GuWrite32(GSP+0x10c,0);
  CHECK(Gu.fault && fake.mmio_writes==writes && GuRootFinish()!=EFI_SUCCESS && !fake.frees);dispose_host_fixture();
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  CHECK(GuConfigWrite(EfiPciIoWidthUint16,4,&memory)==EFI_SUCCESS);
  ModelLeaves[1][1]&=~(3ULL<<61);
  CHECK(GuEnableMaster()!=EFI_SUCCESS && !(config[4]&4) && ModelBridge[1]==3);
  CHECK(GuRootFinish()==EFI_SUCCESS && GuRootClean());dispose_host_fixture();
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  CHECK(GuArenaAllocate(4096,&p,&d)==EFI_SUCCESS);CHECK(GuConfigWrite(EfiPciIoWidthUint16,4,&memory)==EFI_SUCCESS);
  Gu.started=TRUE;Gu.flrs=1;*(UINT16 *)(config+0x82)|=0x20;
  CHECK(GuArenaFreeExact(p,d,4096)!=EFI_SUCCESS && Gu.retained && Gu.dma_count==1);
  CHECK(GuRootFinish()!=EFI_SUCCESS && !fake.frees && !fake.unmaps);dispose_host_fixture();
  puts("UR2 three audit guard regressions PASS.");
  for(int fault=21;fault<=25;fault++) {
    ModelSetup(SUCCESS,fault);CHECK(GuRootPrepare()!=EFI_SUCCESS);
    CHECK(!fake.mmio_writes && !fake.pci_writes);
    EFI_STATUS finished=GuRootFinish();
    if(fault<=23)CHECK(finished==EFI_SUCCESS && GuRootClean() && !fake.live_buffers && !fake.live_maps);
    else CHECK(finished!=EFI_SUCCESS && !GuRootClean() && !fake.frees && !fake.unmaps);
    dispose_host_fixture();
  }
  ModelSetup(SUCCESS,0);CHECK(GuRootPrepare()==EFI_SUCCESS);
  CHECK(GuArenaAllocate(GU_BANK_BYTES+1,&p,&d)==EFI_OUT_OF_RESOURCES && !p && !d);
  CHECK(GuArenaAllocate(GU_BANK_BYTES-4096,&p,&d)==EFI_SUCCESS);
  VOID *q;UINT64 e;CHECK(GuArenaAllocate(8192,&q,&e)==EFI_SUCCESS && q==UrBank[1].cpu && e==UrBank[1].dma);
  CHECK(GuArenaFreeExact(p,d,GU_BANK_BYTES-4096)==EFI_SUCCESS && GuArenaFreeExact(q,e,8192)==EFI_SUCCESS);
  CHECK(GuRootFinish()==EFI_SUCCESS);dispose_host_fixture();
  puts("UR2 partial acquire/grant rollback, duplicate identity/range refusal and bank-crossing cases PASS.");
  for(UINTN pages=511;pages<=513;pages++) {
    ModelSetup(SUCCESS,0);VOID *cpu=NULL,*token=NULL;UINT64 dma=0;UINTN bytes=pages*4096;
    CHECK(ModelAllocate(&ModelRoot,AllocateAnyPages,EfiBootServicesData,pages,&cpu,0)==EFI_SUCCESS);
    CHECK(ModelMap(&ModelRoot,EfiPciOperationBusMasterCommonBuffer,cpu,&bytes,&dma,&token)==EFI_SUCCESS);
    UrCacheCount=0;UR_LEAF leaf;CHECK(UrLeaf(dma,(UINTN)cpu,&leaf)==EFI_SUCCESS && leaf.level==(pages<512?1U:2U));
    UINTN gran=pages<512?4096:2097152;
    CHECK(RbLe((UINT8 *)token+0x28,8)==((bytes+((UINTN)cpu&(gran-1))+gran-1)/gran*gran/4096));
    dispose_host_fixture();
  }
  puts("UR2 native 511/512/513 page pool/offset/token boundaries PASS.");
  for(UINTN i=0;i<5;i++)free((VOID *)GuAssets[i].firmware.data);
  puts("UR2 integration/lifecycle/capacity models PASS; no hardware interfaces called.");return 0;
}
