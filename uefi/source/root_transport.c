/* SPDX-License-Identifier: GPL-2.0-only
 * UR2 transport for the captured N.1.61A15 / 10de:249c:11141d05 machine.
 * The private PCI-shaped view is an internal call adapter, never installed
 * as a protocol or given to the firmware's handle resolver. SetAttribute
 * receives OUR loaded-image handle and OUR firmware mapping token only.
 */
#include "port.h"
#include "app_io.h"
#include "runtime.h"
#include <Protocol/GraphicsOutput.h>
#include <Guid/GlobalVariable.h>
#ifndef GU_ROOT_HOST_TEST
#include "observer/permission_probe.c"
#else
#include "tests/root_observer_model.h"
#endif

typedef struct { UINT64 pte, raw; UINTN perms, level; } UR_LEAF;
typedef struct { UINT64 address,iova_base; UINT64 before[512]; UINT8 owner[512]; } UR_TABLE;
typedef struct { UINTN offset, requested, rounded; BOOLEAN live; } UR_SLOT;
static EFI_HANDLE UrImage;
static EFI_SYSTEM_TABLE *UrSystem;
static EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *UrRoot;
static EDKII_IOMMU_PROTOCOL *UrIommu;
static EFI_PCI_IO_PROTOCOL UrView;
typedef struct {
  VOID *cpu,*token;
  UINT64 dma;
  UINTN bytes;
  BOOLEAN owned,mapped,granted,seen;
} UR_BANK;
static UR_BANK UrBank[GU_BANK_COUNT];
static BOOLEAN UrUncertain, UrGpuTouched, UrBridgeTouched;
static BOOLEAN UrPrepared, UrCleanProof, UrCleanupPermissions;
static BOOLEAN UrPrepareCalled;
static UINTN UrUsed, UrSlots, UrTableCount;
static UR_SLOT UrSlot[32768];
static UR_TABLE UrTable[GU_TABLE_LIMIT];
/* Fresh per proof. A private page is RAM-gated and read once per proof;
 * no cache survives a firmware Map/SetAttribute/Unmap callback. */
typedef struct {UINT64 address,words[512];} UR_CACHE;
static UR_CACHE UrCache[GU_TABLE_LIMIT];
static UINTN UrCacheCount;
static BOOLEAN UrCachedWord(UINT64 at,UINT64 *value) {
  UINT64 page=at&~4095ULL;UINTN k=0;
  for(;k<UrCacheCount;k++)if(UrCache[k].address==page)break;
  if(k==UrCacheCount) {
    if(k==GU_TABLE_LIMIT || !DpRead(page,UrCache[k].words,4096))return FALSE;
    UrCache[k].address=page;UrCacheCount++;
  }
  *value=UrCache[k].words[(at&4095)/8];return TRUE;
}

/* These were observational in DP1; an unlock attempt requires the captured
 * hybrid policy and absence of a published GPU/parent controller. Recheck
 * after the operator wait. Never change a variable or install a protocol. */
static EFI_STATUS UrPolicy(VOID) {
  EFI_GUID setup={0xec87d643,0xeba4,0x4bb5,{0xa1,0xe5,0x3f,0x3e,0x36,0xb2,0x0d,0xa9}};
  EFI_GUID global=EFI_GLOBAL_VARIABLE;
  UINT8 data[0x1a7],secure=0xff;UINTN n=sizeof(data);UINT32 attrs=0;
  if(!UrSystem || !UrSystem->RuntimeServices || !UrSystem->RuntimeServices->GetVariable)return EFI_UNSUPPORTED;
  EFI_STATUS s=UrSystem->RuntimeServices->GetVariable(L"Setup",&setup,&attrs,&n,data);
  if(s!=EFI_SUCCESS || n!=sizeof(data) || data[0x1a4]!=0)return EFI_UNSUPPORTED;
  n=1;s=UrSystem->RuntimeServices->GetVariable(L"SecureBoot",&global,&attrs,&n,&secure);
  if(s!=EFI_SUCCESS || n!=1 || secure!=0)return EFI_UNSUPPORTED;
  EFI_GUID guid=EFI_PCI_IO_PROTOCOL_GUID;EFI_HANDLE *hs=NULL;UINTN count=0;
  s=Gu.bs->LocateHandleBuffer(ByProtocol,&guid,NULL,&count,&hs);
  if(s!=EFI_SUCCESS)return s;
  if(!hs || !count || count>4096)s=EFI_BAD_BUFFER_SIZE;
  for(UINTN i=0;s==EFI_SUCCESS && i<count;i++) {
    EFI_PCI_IO_PROTOCOL *pci=NULL;UINTN segment,bus,device,function;
    s=Gu.bs->HandleProtocol(hs[i],&guid,(VOID **)&pci);
    if(s!=EFI_SUCCESS || !pci || !pci->GetLocation){s=EFI_UNSUPPORTED;break;}
    s=pci->GetLocation(pci,&segment,&bus,&device,&function);
    if(s==EFI_SUCCESS && !segment &&
       ((bus==1 && !device && !function) || (!bus && device==1 && function==1)))s=EFI_ACCESS_DENIED;
  }
  if(hs) {EFI_STATUS closed=Gu.bs->FreePool(hs);if(s==EFI_SUCCESS)s=closed;}
  return s;
}

/* DP1v3r6's four-level reader. No page-table write exists in this module. */
static EFI_STATUS UrLeaf(UINT64 iova, UINT64 expected, UR_LEAF *leaf) {
  const DP_IOMMU *info=&DpInitialTables;
  if(iova>0xffffffffULL)return EFI_UNSUPPORTED;
  UINT64 table=info->root,visited[4]={0};UINTN level=4,permissions=(UINTN)((info->dte[0]>>61)&3);
  memset(leaf,0,sizeof(*leaf));
  for(UINTN depth=0;depth<4;depth++) {
    if(!table || (table&4095))return EFI_COMPROMISED_DATA;
    for(UINTN j=0;j<depth;j++)if(visited[j]==table)return EFI_COMPROMISED_DATA;
    visited[depth]=table;
    UINTN shift=12+9*(level-1);UINT64 index=(iova>>shift)&511,entry=0,at=table+index*8;
    if(!UrCachedWord(at,&entry))return EFI_ACCESS_DENIED;
    if(!(entry&1)){leaf->pte=at;leaf->raw=entry;leaf->level=level;return EFI_NOT_FOUND;}
    permissions&=(UINTN)((entry>>61)&3);
    UINTN next=(UINTN)((entry>>9)&7);
    if(next==0) {
      UINT64 mask=(1ULL<<shift)-1,physical=entry&0x000ffffffffff000ULL;
      if(physical&mask)return EFI_COMPROMISED_DATA;
      physical|=iova&mask;
      leaf->pte=at;leaf->raw=entry;leaf->perms=permissions;leaf->level=level;
      return physical==expected?EFI_SUCCESS:EFI_COMPROMISED_DATA;
    }
    if(next!=level-1)return EFI_UNSUPPORTED;
    level=next;table=entry&0x000ffffffffff000ULL;
  }
  return EFI_COMPROMISED_DATA;
}
static EFI_STATUS UrContext(VOID) {
  UINT8 globals[0x60],dtes[64];
  if(!UrRoot || !UrIommu || !DpRead(DpIommuBase+0x6968,globals,sizeof(globals)) ||
     !DpRead(DpInitialTables.table+0x100*32,dtes,sizeof(dtes)))return EFI_ACCESS_DENIED;
  if(RbLe(globals+0x10,8)!=DpInitialTables.table || RbLe(globals+0x30,8)!=DpInitialTables.root ||
     globals[0x58]!=1)return EFI_COMPROMISED_DATA;
  for(UINTN i=0;i<4;i++)if(RbLe(dtes+i*8,8)!=DpInitialTables.dte[i] ||
     RbLe(dtes+32+i*8,8)!=DpInitialTables.audio[i])return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static EFI_STATUS UrTokenCheck(UINTN m) {
  UINT8 token[0x48];UR_BANK *bank=&UrBank[m];
  if(!bank->mapped || !bank->token || !DpRead((UINTN)bank->token,token,sizeof(token)))return EFI_ACCESS_DENIED;
  if(!bank->bytes || bank->bytes>GU_BANK_BYTES || RbLe(token,4)!=0x50414d41 || RbLe(token+0x18,4)!=2 ||
     RbLe(token+0x20,8)!=bank->bytes || RbLe(token+0x28,8)!=bank->bytes/4096 ||
     RbLe(token+0x30,8)!=(UINTN)bank->cpu || RbLe(token+0x38,8)!=bank->dma)return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static EFI_STATUS UrTokens(VOID) {
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].mapped && UrTokenCheck(m)!=EFI_SUCCESS)return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static EFI_STATUS UrTablesCheck(VOID) {
  UrCacheCount=0;EFI_STATUS s=UrContext();if(s!=EFI_SUCCESS)return s;
  for(UINTN k=0;k<UrTableCount;k++) {
    UINT64 ignored;
    if(!UrCachedWord(UrTable[k].address,&ignored))return EFI_ACCESS_DENIED;
    UINTN c=0;while(UrCache[c].address!=UrTable[k].address)c++;
    for(UINTN i=0;i<512;i++) {
      UINT64 want=UrTable[k].before[i];UINTN owner=UrTable[k].owner[i];
      if(owner) {
        UR_BANK *bank=&UrBank[owner-1];
        want=!bank->mapped?0:(want&~(3ULL<<61))|
          ((UrCleanupPermissions && bank->granted)?(UrCache[c].words[i]&(3ULL<<61)):(bank->granted?3ULL<<61:0));
      }
      if(UrCache[c].words[i]!=want) {
        GuLog("leaf/table mismatch at=%#llx expected=%#llx actual=%#llx\n",
          (unsigned long long)(UrTable[k].address+i*8),(unsigned long long)want,(unsigned long long)UrCache[c].words[i]);
        return EFI_COMPROMISED_DATA;
      }
    }
  }
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].seen) {
    UR_BANK *bank=&UrBank[m];
    for(UINTN p=0;p<bank->bytes/4096;) {
      UR_LEAF leaf;s=UrLeaf(bank->dma+p*4096ULL,(UINTN)bank->cpu+p*4096ULL,&leaf);
      if(!bank->mapped) {if(s!=EFI_NOT_FOUND || leaf.raw)return EFI_COMPROMISED_DATA;}
      else if(s!=EFI_SUCCESS || leaf.level!=1 || (!(UrCleanupPermissions && bank->granted) && leaf.perms!=(bank->granted?3U:0U)))return EFI_COMPROMISED_DATA;
      /* The full leaf page above proves every entry. Rewalk its bound route
       * once per bank/table intersection; require that exact physical table,
       * so an alternate page with a matching first entry cannot pass. */
      UINT64 iova=bank->dma+p*4096ULL;UINTN k=0;
      for(;k<UrTableCount;k++)if(UrTable[k].address==(leaf.pte&~4095ULL) &&
        UrTable[k].iova_base==(iova&~0x1fffffULL))break;
      if(k==UrTableCount || leaf.level!=1)return EFI_COMPROMISED_DATA;
      p+=512-(UINTN)((iova>>12)&511);
    }
  }
  return EFI_SUCCESS;
}
static EFI_STATUS UrSnapshot(VOID) {
  UrTableCount=UrCacheCount=0;
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].mapped) {
    UR_BANK *bank=&UrBank[m];
    for(UINTN p=0;p<bank->bytes/4096;p++) {
      UR_LEAF leaf;EFI_STATUS s=UrLeaf(bank->dma+p*4096ULL,(UINTN)bank->cpu+p*4096ULL,&leaf);
      if(s!=EFI_SUCCESS || leaf.level!=1 || leaf.perms || (leaf.raw&(3ULL<<61)))return EFI_COMPROMISED_DATA;
      UINT64 table=leaf.pte&~4095ULL;UINTN k=0;
      for(;k<UrTableCount;k++)if(UrTable[k].address==table)break;
      if(k==UrTableCount) {
        if(k==GU_TABLE_LIMIT)return EFI_OUT_OF_RESOURCES;
        UINTN c=0;while(c<UrCacheCount && UrCache[c].address!=table)c++;
        if(c==UrCacheCount)return EFI_COMPROMISED_DATA;
        memcpy(UrTable[k].before,UrCache[c].words,4096);
        UrTable[k].address=table;UrTable[k].iova_base=(bank->dma+p*4096ULL)&~0x1fffffULL;
        memset(UrTable[k].owner,0,512);UrTableCount++;
      }
      if(UrTable[k].iova_base!=((bank->dma+p*4096ULL)&~0x1fffffULL))return EFI_COMPROMISED_DATA;
      UINTN slot=(leaf.pte&4095)/8;
      if(UrTable[k].owner[slot] || UrTable[k].before[slot]!=leaf.raw)return EFI_COMPROMISED_DATA;
      UrTable[k].owner[slot]=(UINT8)(m+1);
    }
    bank->seen=TRUE;
  }
  return UrTablesCheck();
}
static EFI_STATUS UrReadConfig(UINT8 bus,UINT8 dev,UINT8 fun,UINTN width,UINT32 offset,VOID *out) {
  if(!UrRoot || !out || width>2 || offset>256-((UINT32)1<<width) || (offset&(((UINT32)1<<width)-1)))return EFI_INVALID_PARAMETER;
  return UrRoot->Pci.Read(UrRoot,(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH)width,EFI_PCI_ADDRESS(bus,dev,fun,offset),1,out);
}
static EFI_STATUS UrCommand(UINT8 bus,UINT16 value) {
  UINT16 now=0xffff;UINT8 dev=bus?0:1,fun=bus?0:1;
  if(bus)UrGpuTouched=TRUE;else UrBridgeTouched=TRUE;
  EFI_STATUS s=UrRoot->Pci.Write(UrRoot,EfiPciWidthUint16,EFI_PCI_ADDRESS(bus,dev,fun,4),1,&value);
  if(s==EFI_SUCCESS)s=UrReadConfig(bus,dev,fun,1,4,&now);
  return s==EFI_SUCCESS && now!=value?EFI_DEVICE_ERROR:s;
}
static EFI_STATUS UrProfile(UINT16 gpu,UINT16 bridge) {
  UINT32 g[64],b[64];
  EFI_STATUS s=UrRoot->Pci.Read(UrRoot,EfiPciWidthUint32,EFI_PCI_ADDRESS(1,0,0,0),64,g);
  if(s==EFI_SUCCESS)s=UrRoot->Pci.Read(UrRoot,EfiPciWidthUint32,EFI_PCI_ADDRESS(0,1,1,0),64,b);
  if(s!=EFI_SUCCESS)return s;
  return g[0]==GU_BOARD_ID && g[11]==GU_BOARD_SUBSYSTEM && g[2]==0x030000a1 &&
    (g[1]&0xffff)==gpu && g[4]==0xfb000000 && (g[24]&0xffff)==0x6801 && (g[25]&3)==0 &&
    (g[30]&0xffff)==0xb410 && (g[31]&0x10000000) &&
    b[0]==0x16331022 && b[6]==0x00010100 && (b[1]&0xffff)==bridge && b[8]==0xfc00fb00 ? EFI_SUCCESS:EFI_UNSUPPORTED;
}
BOOLEAN GuRootDisplay(VOID) {
  EFI_GUID guid=EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;EFI_HANDLE *hs=NULL;UINTN n=0;BOOLEAN good=FALSE;
  EFI_STATUS s=Gu.bs->LocateHandleBuffer(ByProtocol,&guid,NULL,&n,&hs);
  if(s==EFI_SUCCESS && hs && n==1) {
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gp=NULL;
    s=Gu.bs->HandleProtocol(hs[0],&guid,(VOID **)&gp);
    if(s==EFI_SUCCESS && gp && gp->Mode && gp->Mode->Info && gp->Mode->SizeOfInfo>=sizeof(*gp->Mode->Info))
      good=gp->Mode->FrameBufferBase==0xfc10000000ULL && gp->Mode->FrameBufferSize==0xe10000 &&
        gp->Mode->Info->HorizontalResolution==2560 && gp->Mode->Info->VerticalResolution==1440;
  }
  if(hs && Gu.bs->FreePool(hs)!=EFI_SUCCESS)good=FALSE;
  return good;
}
static EFI_STATUS EFIAPI UrPciRead(EFI_PCI_IO_PROTOCOL *self,EFI_PCI_IO_PROTOCOL_WIDTH w,UINT32 o,UINTN n,VOID *v) {
  if(self!=&UrView || n!=1)return EFI_INVALID_PARAMETER;
  return UrReadConfig(1,0,0,w,o,v);
}
static EFI_STATUS EFIAPI UrPciWrite(EFI_PCI_IO_PROTOCOL *self,EFI_PCI_IO_PROTOCOL_WIDTH w,UINT32 o,UINTN n,VOID *v) {
  if(self!=&UrView || !v || n!=1 || w>2 || o>256-((UINT32)1<<w) || (o&(((UINT32)1<<w)-1)))return EFI_INVALID_PARAMETER;
  UINT32 value=(UINT32)RbLe(v,(UINTN)1<<w);BOOLEAN allowed=FALSE;
  if(w==1 && o==4 && (value==0 || value==2 || value==6))allowed=TRUE;
  if(Gu.saved && Gu.flrs==1) {
    if(w==2 && o>=0x10 && o<=0x24 && value==Gu.saved_config[o/4])allowed=TRUE;
    if(w==2 && o==0x30 && value==(Gu.saved_config[12]&~1U))allowed=TRUE;
    if(w==1 && o==0x0c && value==(UINT16)Gu.saved_config[3])allowed=TRUE;
    if(w==0 && o==0x3c && value==(UINT8)Gu.saved_config[15])allowed=TRUE;
    if(w==1 && o==0x80 && value==Gu.saved_devctl)allowed=TRUE;
    if(w==1 && o==0xa0 && value==Gu.saved_devctl2)allowed=TRUE;
  }
  if(Gu.saved && Gu.flrs==1 && w==1 && o==0x80 && value==(UINT16)(Gu.saved_devctl|0x8000))allowed=TRUE;
  if(!allowed || !Gu.armed || !Gu.owned)return EFI_ACCESS_DENIED;
  if((Gu.fault || !GuLogReady()) && !(o==4 && w==1 && !(value&4)))return EFI_ACCESS_DENIED;
  if(o==4) {
    if(value==6 && UrProfile(2,7)!=EFI_SUCCESS)return EFI_NOT_READY;
    return UrCommand(1,(UINT16)value);
  }
  return UrRoot->Pci.Write(UrRoot,(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH)w,0x01000000ULL|o,1,v);
}
static BOOLEAN UrWriteAllowed(UINT64 o) {
  if(o==0x82381c || o==0x823820)return TRUE;
  const UINT32 bases[]={0x110000,0x840000};
  const UINT32 offsets[]={0x40,0x44,0x84,0x100,0x104,0x10c,0x110,0x114,0x118,0x11c,0x128,0x130,
    0x3c0,0x600,0x624,0x1180,0x1198,0x119c,0x1210,0x1668};
  for(UINTN b=0;b<2;b++)for(UINTN i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++)if(o==bases[b]+offsets[i])return TRUE;
  return FALSE;
}
static EFI_STATUS EFIAPI UrMemRead(EFI_PCI_IO_PROTOCOL *self,EFI_PCI_IO_PROTOCOL_WIDTH w,UINT8 bar,UINT64 o,UINTN n,VOID *v) {
  UINT16 command=0;
  if(self!=&UrView || !v || bar || !n || (w!=0 && w!=2) || o>=GU_BAR_SIZE || n>(GU_BAR_SIZE-o)/((UINTN)1<<w) || (o&(((UINT32)1<<w)-1)))return EFI_INVALID_PARAMETER;
  EFI_STATUS s=UrReadConfig(1,0,0,1,4,&command);if(s!=EFI_SUCCESS || !(command&2))return EFI_NOT_READY;
  return UrRoot->Mem.Read(UrRoot,(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH)w,Gu.bar_base+o,n,v);
}
static EFI_STATUS EFIAPI UrMemWrite(EFI_PCI_IO_PROTOCOL *self,EFI_PCI_IO_PROTOCOL_WIDTH w,UINT8 bar,UINT64 o,UINTN n,VOID *v) {
  BOOLEAN active=UrProfile(6,7)==EFI_SUCCESS;
  BOOLEAN postFlr=Gu.flrs==1 && o==0x8403c0 && UrProfile(2,3)==EFI_SUCCESS;
  if(self!=&UrView || !v || bar || w!=2 || n!=1 || (o&3) || !UrWriteAllowed(o) || !Gu.armed ||
     Gu.fault || Gu.retained || !GuLogReady() || !UrPrepared || UrContext()!=EFI_SUCCESS || (!active && !postFlr))return EFI_ACCESS_DENIED;
  return UrRoot->Mem.Write(UrRoot,EfiPciWidthUint32,Gu.bar_base+o,1,v);
}
static UINT64 UrAttributes(UINT16 c) {
  return (c&1?EFI_PCI_IO_ATTRIBUTE_IO:0)|(c&2?EFI_PCI_IO_ATTRIBUTE_MEMORY:0)|(c&4?EFI_PCI_IO_ATTRIBUTE_BUS_MASTER:0);
}
static EFI_STATUS UrDisableMaster(VOID) {
  UINT16 command=0xffff,pending=0xffff;EFI_STATUS s=UrReadConfig(1,0,0,1,4,&command);
  if(s!=EFI_SUCCESS || command==0xffff)return EFI_DEVICE_ERROR;
  s=UrCommand(1,command&~4U);if(s!=EFI_SUCCESS)return s;
  for(UINTN wait=0;wait<=1000000;wait+=1000) {
    s=UrReadConfig(1,0,0,1,0x82,&pending);if(s!=EFI_SUCCESS || pending==0xffff)return EFI_DEVICE_ERROR;
    if(!(pending&0x20))return UrBridgeTouched?UrCommand(0,3):EFI_SUCCESS;
    if(wait<1000000)GuStall(1000);
  }
  return EFI_TIMEOUT;
}
static EFI_STATUS EFIAPI UrAttribute(EFI_PCI_IO_PROTOCOL *self,EFI_PCI_IO_PROTOCOL_ATTRIBUTE_OPERATION op,UINT64 attributes,UINT64 *result) {
  if(self!=&UrView)return EFI_INVALID_PARAMETER;
  if(op==EfiPciIoAttributeOperationSupported) {if(!result)return EFI_INVALID_PARAMETER;*result=EFI_PCI_IO_ATTRIBUTE_IO|EFI_PCI_IO_ATTRIBUTE_MEMORY|EFI_PCI_IO_ATTRIBUTE_BUS_MASTER;return EFI_SUCCESS;}
  if(op==EfiPciIoAttributeOperationGet) {UINT16 c=0xffff;EFI_STATUS s=UrReadConfig(1,0,0,1,4,&c);if(!result || s!=EFI_SUCCESS || c==0xffff)return EFI_DEVICE_ERROR;*result=UrAttributes(c);return EFI_SUCCESS;}
  if(attributes!=EFI_PCI_IO_ATTRIBUTE_BUS_MASTER)return EFI_UNSUPPORTED;
  if(op==EfiPciIoAttributeOperationDisable)return UrDisableMaster();
  if(op!=EfiPciIoAttributeOperationEnable || Gu.fault || !GuLogReady() || !UrPrepared || Gu.started ||
     !GuRootDisplay() || UrPolicy()!=EFI_SUCCESS || UrProfile(2,3)!=EFI_SUCCESS ||
     UrTokens()!=EFI_SUCCESS || UrTablesCheck()!=EFI_SUCCESS)return EFI_ACCESS_DENIED;
  EFI_STATUS s=UrCommand(0,7);if(s==EFI_SUCCESS)s=UrCommand(1,6);return s;
}
static EFI_STATUS EFIAPI UrFlush(EFI_PCI_IO_PROTOCOL *self) {
  if(self!=&UrView || !UrRoot->Flush)return EFI_UNSUPPORTED;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  return UrRoot->Flush(UrRoot);
}
EFI_PCI_IO_PROTOCOL *GuRootView(VOID) { return &UrView; }
EFI_STATUS GuRootDiscover(EFI_HANDLE image,EFI_SYSTEM_TABLE *t,EFI_FILE_PROTOCOL *log) {
  UrImage=image;UrSystem=t;DpBs=t->BootServices;DpLog=log;DpLogStatus=EFI_SUCCESS;DpBytesLogged=0;
  memset(UrBank,0,sizeof(UrBank));UrUncertain=UrPrepared=UrCleanProof=UrCleanupPermissions=FALSE;UrCacheCount=0;
  UrGpuTouched=UrBridgeTouched=UrPrepareCalled=FALSE;UrUsed=UrSlots=UrTableCount=0;memset(UrSlot,0,sizeof(UrSlot));
  EFI_STATUS s=DpPreamble(t,&UrRoot,&UrIommu);
  if(s!=EFI_SUCCESS || DpLogStatus!=EFI_SUCCESS)return s==EFI_SUCCESS?DpLogStatus:s;
  if(!UrRoot->Pci.Write || !UrRoot->Mem.Read || !UrRoot->Mem.Write || !UrRoot->AllocateBuffer ||
     !UrRoot->Map || !UrRoot->Unmap || !UrRoot->FreeBuffer || !UrRoot->Flush || !UrIommu->SetAttribute)return EFI_UNSUPPORTED;
  EFI_GUID pci=EFI_PCI_IO_PROTOCOL_GUID;VOID *native=NULL;
  if(t->BootServices->HandleProtocol(image,&pci,&native)==EFI_SUCCESS || native)return EFI_UNSUPPORTED;
  if(!GuRootDisplay() || UrProfile(0,3)!=EFI_SUCCESS || UrPolicy()!=EFI_SUCCESS)return EFI_UNSUPPORTED;
  memset(&UrView,0,sizeof(UrView));UrView.Pci.Read=UrPciRead;UrView.Pci.Write=UrPciWrite;
  UrView.Mem.Read=UrMemRead;UrView.Mem.Write=UrMemWrite;UrView.Attributes=UrAttribute;UrView.Flush=UrFlush;
  return EFI_SUCCESS;
}
EFI_STATUS GuRootPrepare(VOID) {
  if(UrPrepareCalled)return EFI_ALREADY_STARTED;
  UrPrepareCalled=TRUE;
  if(!Gu.armed || !GuLogReady() || DpLogStatus!=EFI_SUCCESS || !GuRootDisplay() ||
     UrPolicy()!=EFI_SUCCESS || UrProfile(0,3)!=EFI_SUCCESS || UrContext()!=EFI_SUCCESS)return EFI_ACCESS_DENIED;
  DP_PCI_STATE fresh;
  EFI_STATUS admission=DpPciState(UrRoot,&fresh);
  if(admission!=EFI_SUCCESS || !DpPciSame(&DpInitialPci,&fresh) || DpLogStatus!=EFI_SUCCESS)return EFI_NOT_READY;
  EFI_STATUS s=EFI_SUCCESS;
  for(UINTN m=0;m<GU_BANK_COUNT;m++) {
    UR_BANK *bank=&UrBank[m];bank->bytes=GU_ARENA_BYTES-m*GU_BANK_BYTES;
    if(bank->bytes>GU_BANK_BYTES)bank->bytes=GU_BANK_BYTES;
    /* A large CPU allocation would be legal, but separate pieces simplify
     * exact ownership and keep every Map strictly in the native small pool. */
    s=UrRoot->AllocateBuffer(UrRoot,AllocateAnyPages,EfiBootServicesData,bank->bytes/4096,&bank->cpu,0);
    if(s!=EFI_SUCCESS || !bank->cpu) {if(bank->cpu)UrUncertain=TRUE;return s==EFI_SUCCESS?EFI_DEVICE_ERROR:s;}
    bank->owned=TRUE;
    if(((UINTN)bank->cpu&4095) || !DpRange((UINTN)bank->cpu,bank->bytes)){UrUncertain=TRUE;return EFI_COMPROMISED_DATA;}
    for(UINTN j=0;j<m;j++)if((UINTN)bank->cpu<(UINTN)UrBank[j].cpu+UrBank[j].bytes &&
      (UINTN)UrBank[j].cpu<(UINTN)bank->cpu+bank->bytes){UrUncertain=TRUE;return EFI_COMPROMISED_DATA;}
    UINTN bytes=bank->bytes;
    s=UrRoot->Map(UrRoot,EfiPciOperationBusMasterCommonBuffer,bank->cpu,&bytes,&bank->dma,&bank->token);
    if(s!=EFI_SUCCESS){if(bank->token)UrUncertain=TRUE;return s;}
    bank->mapped=TRUE;
    if(bytes!=bank->bytes || !bank->dma || (bank->dma&4095) || bank->dma>0xffffffffULL ||
       bank->bytes-1>0xffffffffULL-bank->dma || !bank->token){UrUncertain=TRUE;return EFI_UNSUPPORTED;}
    for(UINTN j=0;j<m;j++)if(bank->token==UrBank[j].token ||
      (bank->dma<UrBank[j].dma+UrBank[j].bytes && UrBank[j].dma<bank->dma+bank->bytes)){
      UrUncertain=TRUE;return EFI_COMPROMISED_DATA;
    }
    s=UrTokenCheck(m);if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
    GuLog("UR2 mapped piece %zu/%u pages=%zu cpu=%#llx dma=%#llx token=%#llx\n",(size_t)(m+1),GU_BANK_COUNT,
      (size_t)(bank->bytes/4096),(unsigned long long)(UINTN)bank->cpu,(unsigned long long)bank->dma,(unsigned long long)(UINTN)bank->token);
    if(!GuLogReady())return EFI_DEVICE_ERROR;
  }
  GuLogText("UR2 verifying all mapping leaves and neighbors before grants.\n");
  s=UrSnapshot();if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
  for(UINTN m=0;m<GU_BANK_COUNT;m++) {
    UR_BANK *bank=&UrBank[m];
    if(!GuLogReady() || DpLogStatus!=EFI_SUCCESS)return EFI_DEVICE_ERROR;
    if(UrTokens()!=EFI_SUCCESS || UrTablesCheck()!=EFI_SUCCESS){UrUncertain=TRUE;return EFI_COMPROMISED_DATA;}
    bank->granted=TRUE;s=UrIommu->SetAttribute(UrIommu,UrImage,bank->token,3);
    EFI_STATUS proof=UrTablesCheck();
    if(s!=EFI_SUCCESS || proof!=EFI_SUCCESS)return s==EFI_SUCCESS?proof:s;
    GuLog("UR2 granted and verified piece %zu/%u\n",(size_t)(m+1),GU_BANK_COUNT);
  }
  UrPrepared=TRUE;return GuLogReady()?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
EFI_STATUS GuArenaAllocate(UINTN n,VOID **cpu,UINT64 *dma) {
  if(!cpu || !dma)return EFI_INVALID_PARAMETER;*cpu=NULL;*dma=0;
  if(!n || n>GU_BANK_BYTES || !UrPrepared || Gu.fault || Gu.retained || !GuLogReady() || UrSlots==32768)return EFI_OUT_OF_RESOURCES;
  UINTN rounded=(n+4095)&~(UINTN)4095,m=UrUsed/GU_BANK_BYTES,offset=UrUsed%GU_BANK_BYTES;
  if(m>=GU_BANK_COUNT)return EFI_OUT_OF_RESOURCES;
  if(rounded>UrBank[m].bytes-offset){m++;offset=0;}
  if(m>=GU_BANK_COUNT || rounded>UrBank[m].bytes)return EFI_OUT_OF_RESOURCES;
  UR_SLOT *slot=&UrSlot[UrSlots++];slot->offset=m*GU_BANK_BYTES+offset;slot->requested=n;slot->rounded=rounded;slot->live=TRUE;
  *cpu=(UINT8 *)UrBank[m].cpu+offset;*dma=UrBank[m].dma+offset;UrUsed=slot->offset+rounded;Gu.dma_count++;
  memset(*cpu,0,rounded);return EFI_SUCCESS;
}
/* A pre-engine error may return safely ONLY after these hardware/ownership
 * proofs. Lack of an engine MMIO write by itself never permits a release. */
static BOOLEAN UrEarlyQuiet(VOID) {
  if(Gu.started || UrUncertain || Gu.retained || UrContext()!=EFI_SUCCESS)return FALSE;
  if(Gu.master_attributes_pending && GuClearMaster()!=EFI_SUCCESS)return FALSE;
  UINT16 command=0xffff,pending=0xffff,bridge=0xffff;
  return UrReadConfig(1,0,0,1,4,&command)==EFI_SUCCESS && command!=0xffff && !(command&4) &&
    UrReadConfig(1,0,0,1,0x82,&pending)==EFI_SUCCESS && pending!=0xffff && !(pending&0x20) &&
    UrReadConfig(0,1,1,1,4,&bridge)==EFI_SUCCESS && bridge==3 && UrTokens()==EFI_SUCCESS;
}
BOOLEAN GuRootContainment(VOID) {
  if(!Gu.started)return UrEarlyQuiet();
  if(Gu.fault || Gu.flrs!=1 || UrContext()!=EFI_SUCCESS)return FALSE;
  UINT16 command=0xffff,pending=0xffff,bridge=0xffff;UINT32 halt=~0U,hi=~0U,reset=~0U,hw=~0U;
  if(UrReadConfig(1,0,0,1,4,&command)!=EFI_SUCCESS || command==0xffff || (command&4) || !(command&2) ||
     UrReadConfig(1,0,0,1,0x82,&pending)!=EFI_SUCCESS || pending==0xffff || (pending&0x20) ||
     UrReadConfig(0,1,1,1,4,&bridge)!=EFI_SUCCESS || bridge!=3)return FALSE;
  if(UrMemRead(&UrView,EfiPciIoWidthUint32,0,0x110100,1,&halt)!=EFI_SUCCESS || halt==~0U ||
     (halt&0xffff0000U)==0xbadf0000U || !(halt&0x10) ||
     UrMemRead(&UrView,EfiPciIoWidthUint32,0,0x1fa828,1,&hi)!=EFI_SUCCESS || hi==~0U || hi>>4 ||
     UrMemRead(&UrView,EfiPciIoWidthUint32,0,0x8403c0,1,&reset)!=EFI_SUCCESS || reset==~0U ||
     (reset&0xffff0000U)==0xbadf0000U || (reset&1) ||
     UrMemRead(&UrView,EfiPciIoWidthUint32,0,0x8400f4,1,&hw)!=EFI_SUCCESS || hw==~0U ||
     (hw&0xffff0000U)==0xbadf0000U || (hw&0x1000))return FALSE;
  GuQuiesced();return Gu.quiesced;
}
EFI_STATUS GuArenaFreeExact(VOID *cpu,UINT64 dma,UINTN n) {
  UINTN m=0,offset=0;
  for(;m<GU_BANK_COUNT;m++)if((UINTN)cpu>=(UINTN)UrBank[m].cpu &&
    (UINTN)cpu-(UINTN)UrBank[m].cpu<UrBank[m].bytes){offset=(UINTN)cpu-(UINTN)UrBank[m].cpu;break;}
  if(m==GU_BANK_COUNT){Gu.retained=TRUE;return EFI_NOT_FOUND;}
  UINTN logical=m*GU_BANK_BYTES+offset,lo=0,hi=UrSlots;
  while(lo<hi){UINTN mid=lo+(hi-lo)/2;if(UrSlot[mid].offset<logical)lo=mid+1;else hi=mid;}
  if(lo==UrSlots || UrSlot[lo].offset!=logical || !UrSlot[lo].live || dma!=UrBank[m].dma+offset ||
     (n && n!=UrSlot[lo].requested) || !GuRootContainment()){Gu.retained=TRUE;return EFI_ACCESS_DENIED;}
  UrSlot[lo].live=FALSE;Gu.dma_count--;return EFI_SUCCESS;
}
EFI_STATUS GuArenaFree(VOID *cpu,UINT64 dma) {return GuArenaFreeExact(cpu,dma,0);}
EFI_STATUS GuRootFinish(VOID) {
  UrCleanProof=FALSE;
  EFI_STATUS s=EFI_SUCCESS;
  if(UrUncertain || Gu.retained || Gu.dma_count || (Gu.started && (!Gu.quiesced || Gu.fault)))return EFI_ACCESS_DENIED;
  if(Gu.master_attributes_pending && (s=GuClearMaster())!=EFI_SUCCESS)return s;
  if(UrGpuTouched) {s=UrDisableMaster();if(s==EFI_SUCCESS)s=UrCommand(1,0);if(s!=EFI_SUCCESS)return s;}
  if(UrBridgeTouched && (s=UrCommand(0,3))!=EFI_SUCCESS)return s;
  if(!Gu.started && UrRoot && !UrEarlyQuiet())return EFI_ACCESS_DENIED;
  UrCleanupPermissions=TRUE;
  if(UrTokens()!=EFI_SUCCESS)return EFI_COMPROMISED_DATA;
  /* If a Map failed with no returned token, earlier exact mappings still
   * need a snapshot before cleanup. Any ambiguous mapping is retained. */
  if(!UrTableCount) {
    s=UrSnapshot();if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
  }
  if(UrTablesCheck()!=EFI_SUCCESS)return EFI_COMPROMISED_DATA;
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].mapped && UrBank[m].granted) {
    UR_BANK *bank=&UrBank[m];
    s=UrIommu->SetAttribute(UrIommu,UrImage,bank->token,0);bank->granted=FALSE;
    EFI_STATUS proof=UrTablesCheck();
    if(s!=EFI_SUCCESS || proof!=EFI_SUCCESS){UrUncertain=TRUE;return s==EFI_SUCCESS?proof:s;}
    GuLog("UR2 revoked and verified piece %zu/%u\n",(size_t)(m+1),GU_BANK_COUNT);
  }
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].mapped) {
    UR_BANK *bank=&UrBank[m];
    if(UrTokenCheck(m)!=EFI_SUCCESS || UrTablesCheck()!=EFI_SUCCESS)return EFI_COMPROMISED_DATA;
    s=UrRoot->Unmap(UrRoot,bank->token);if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
    bank->mapped=FALSE;bank->token=NULL;
    s=UrTablesCheck();if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
    GuLog("UR2 unmapped and absence verified piece %zu/%u\n",(size_t)(m+1),GU_BANK_COUNT);
  }
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].owned) {
    UR_BANK *bank=&UrBank[m];
    s=UrRoot->FreeBuffer(UrRoot,bank->bytes/4096,bank->cpu);if(s!=EFI_SUCCESS){UrUncertain=TRUE;return s;}
    bank->owned=FALSE;bank->cpu=NULL;
  }
  DP_PCI_STATE final;
  s=DpPciState(UrRoot,&final);
  if(s!=EFI_SUCCESS || !DpPciSame(&DpInitialPci,&final))return s==EFI_SUCCESS?EFI_COMPROMISED_DATA:s;
  UrPrepared=FALSE;UrCleanProof=TRUE;return GuLogReady() && DpLogStatus==EFI_SUCCESS?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
BOOLEAN GuRootClean(VOID) {
  if(!UrCleanProof || UrPrepared || UrUncertain || Gu.master_attributes_pending || Gu.retained || Gu.dma_count)return FALSE;
  for(UINTN m=0;m<GU_BANK_COUNT;m++)if(UrBank[m].owned || UrBank[m].mapped || UrBank[m].granted)return FALSE;
  return TRUE;
}
