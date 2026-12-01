/* SPDX-License-Identifier: GPL-2.0-only
 * DP1v3: the DP1v2 observer's helpers, unchanged. Exact BIOS code matching
 * precedes every private read; private reads are confined to allocated RAM.
 * DP1v2's nine mapping trials are not in this build. dma_probe.c owns the one
 * mapping and every write path (see DvWrite's allowlist there).
 */
#include <Uefi.h>
#include <Protocol/PciIo.h>
#include <Protocol/LoadedImage.h>
#include "iommu_protocol.h"
#include "root_bridge.c"
#include "bios_fingerprints.h"

static EFI_GUID DpPciGuid=EFI_PCI_IO_PROTOCOL_GUID;
static EFI_GUID DpImageGuid=EFI_LOADED_IMAGE_PROTOCOL_GUID;
static EFI_GUID DpIommuGuid=EDKII_IOMMU_PROTOCOL_GUID;
static EFI_BOOT_SERVICES *DpBs;
static EFI_FILE_PROTOCOL *DpLog;
static EFI_STATUS DpLogStatus;
static UINT64 DpMapStorage[16384]; /* 128 KiB; no allocation inside RAM reader. */
static UINTN DpMapSize,DpDescSize;
static UINT32 DpMapVersion;
static UINTN DpBytesLogged;

static VOID DpText(const char *s) {
  if(DpLogStatus!=EFI_SUCCESS)return;
  UINTN n=0;while(s[n])n++;
  if(n>524288-DpBytesLogged){DpLogStatus=EFI_BAD_BUFFER_SIZE;return;}
  DpBytesLogged+=n;DpLogStatus=RbText(DpLog,s);
}
static VOID DpField(const char *s,UINT64 v) {
  DpText(s);char b[17];for(UINTN i=0;i<16;i++)b[i]="0123456789abcdef"[(v>>((15-i)*4))&15];
  b[16]=0;DpText(b);
}
static VOID DpResult(const char *s,EFI_STATUS v){DpField(s,v);DpText("\r\n");}
static BOOLEAN DpRange(UINT64 at,UINT64 size) {
  return at>=4096 && size && at<0x0000800000000000ULL && size<=0x0000800000000000ULL-at;
}
static BOOLEAN DpRamType(UINT32 t) {
  return t==EfiLoaderCode || t==EfiLoaderData || t==EfiBootServicesCode ||
    t==EfiBootServicesData || t==EfiRuntimeServicesCode || t==EfiRuntimeServicesData;
}
/* Require the entire range in one allocated RAM descriptor. Reject ambiguous
 * overlaps, free RAM, MMIO, reserved, read-protected, overflow and map failure.
 * Conservative cross-descriptor refusal is an intentional safe skip. */
static BOOLEAN DpAllowed(UINT64 at,UINTN size) {
  if(!DpRange(at,size) || DpMapVersion!=EFI_MEMORY_DESCRIPTOR_VERSION ||
     DpDescSize<sizeof(EFI_MEMORY_DESCRIPTOR) || DpDescSize>256 ||
     DpMapSize>sizeof(DpMapStorage) || DpMapSize%DpDescSize ||
     DpMapSize/DpDescSize>2048)return FALSE;
  UINTN found=0;
  for(UINTN off=0;off<DpMapSize;off+=DpDescSize) {
    const EFI_MEMORY_DESCRIPTOR *d=(const VOID *)((const UINT8 *)DpMapStorage+off);
    if(d->NumberOfPages>0xffffffffffffffffULL/4096)return FALSE;
    UINT64 n=d->NumberOfPages*4096;
    if(d->PhysicalStart>0xffffffffffffffffULL-n)return FALSE;
    if(at<d->PhysicalStart+n && d->PhysicalStart<at+size) {
      if(!DpRamType(d->Type) || (d->Attribute&EFI_MEMORY_RP) ||
         at<d->PhysicalStart || at+size>d->PhysicalStart+n)return FALSE;
      found++;
    }
  }
  return found==1;
}
static BOOLEAN DpRead(UINT64 at,VOID *out,UINTN size) {
  UINTN key=0;DpMapSize=sizeof(DpMapStorage);DpDescSize=0;DpMapVersion=0;
  if(!out || !DpBs || !DpBs->GetMemoryMap || !DpRange(at,size) || size>4096)return FALSE;
  EFI_STATUS s=DpBs->GetMemoryMap(&DpMapSize,(VOID *)DpMapStorage,&key,&DpDescSize,&DpMapVersion);
  if(s!=EFI_SUCCESS || !DpAllowed(at,size))return FALSE;
  /* Only this helper dereferences private memory, after the RAM range gate. */
  const volatile UINT8 *p=(const volatile UINT8 *)(UINTN)at;UINT8 *q=out;
  for(UINTN i=0;i<size;i++)q[i]=p[i];return TRUE;
}
static BOOLEAN DpQword(UINT64 at,UINT64 *out){return DpRead(at,out,8);}

/* Compare every executable byte from the ROM. All three reference code
 * sections have zero PE relocations, checked when generating fingerprints. */
static EFI_STATUS DpImage(UINT64 function,UINTN rva,UINTN expectedSize,
                          UINTN codeRva,const UINT8 *code,UINTN codeSize,UINT64 *base) {
  EFI_HANDLE *hs=NULL;UINTN n=0;*base=0;
  if(function<rva)return EFI_UNSUPPORTED;
  UINT64 candidate=function-rva;
  if(!DpRange(candidate,expectedSize))return EFI_UNSUPPORTED;
  EFI_STATUS s=DpBs->LocateHandleBuffer(ByProtocol,&DpImageGuid,NULL,&n,&hs);
  if(s!=EFI_SUCCESS)return s;
  if(!hs || n>4096){if(hs)DpBs->FreePool(hs);return EFI_BAD_BUFFER_SIZE;}
  UINTN matches=0;
  for(UINTN i=0;i<n;i++) {
    EFI_LOADED_IMAGE_PROTOCOL *p=NULL;
    if(DpBs->HandleProtocol(hs[i],&DpImageGuid,(VOID **)&p)==EFI_SUCCESS && p &&
       (UINTN)p->ImageBase==candidate && p->ImageSize>=expectedSize &&
       p->ImageSize<=((expectedSize+4095)&~4095ULL))matches++;
  }
  DpBs->FreePool(hs);
  if(matches!=1)return EFI_NOT_FOUND;
  UINT8 data[512];
  for(UINTN i=0;i<codeSize;) {
    UINTN bytes=codeSize-i;if(bytes>sizeof(data))bytes=sizeof(data);
    UINTN pageLeft=4096-((candidate+codeRva+i)&4095);if(bytes>pageLeft)bytes=pageLeft;
    if(!DpRead(candidate+codeRva+i,data,bytes))return EFI_ACCESS_DENIED;
    for(UINTN j=0;j<bytes;j++)if(data[j]!=code[i+j]) {
      DpField("code-mismatch-rva=0x",codeRva+i+j);DpText("\r\n");return EFI_COMPROMISED_DATA;
    }
    i+=bytes;
  }
  *base=candidate;return EFI_SUCCESS;
}
static VOID DpRaw(const char *label,UINT64 address,const UINT8 *data,UINTN size) {
  DpText(label);DpField(" address=0x",address);DpText("\r\n");
  for(UINTN at=0;at<size;at+=8) {
    UINTN n=size-at;if(n>8)n=8;
    DpField("raw-offset=0x",at);DpField(" value=0x",RbLe(data+at,n));DpText("\r\n");
  }
}
static BOOLEAN DpNode(UINT64 at,UINT64 root,UINT8 data[0x3c8]) {
  return !(at&7) && DpRead(at,data,0x3c8) && RbLe(data+0xa8,8)==at &&
    RbLe(data+0x2f0,8)==0x24494350494d4124ULL && RbLe(data+0xb8,8)==root &&
    (RbLe(data+0xd0,4)==1 || RbLe(data+0xd0,4)==2 || RbLe(data+0xd0,4)==5);
}
static VOID DpNodeLog(UINT64 at,const UINT8 *d) {
  DpField("pci-private-node=0x",at);DpField(" kind=0x",RbLe(d+0xd0,4));
  DpField(" bdf-packed=0x",RbLe(d+0xd8,8));DpField(" public_handle=0x",RbLe(d+0xe0,8));
  DpField(" parent=0x",RbLe(d+0xc0,8));DpText("\r\n");
  DpRaw("pci-private-header",at+0xa0,d+0xa0,0x70);
  DpRaw("pci-private-flags-raw",at+0x2b0,d+0x2b0,0x118);
}
static EFI_STATUS DpTree(EFI_PCI_IO_PROTOCOL *audio,EFI_HANDLE handle,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *root,
                         UINT64 pciBase,EDKII_IOMMU_PROTOCOL *iommu) {
  UINT8 a[0x3c8],p[0x3c8],c[0x3c8];UINT64 at=(UINTN)audio,rb=(UINTN)root,bound=0;
  if(!DpNode(at,rb,a) || RbLe(a+0xe0,8)!=(UINTN)handle ||
     RbLe(a+0xd8,4)!=0x01000100 || RbLe(a+0xd0,4)!=5)return EFI_COMPROMISED_DATA;
  DpNodeLog(at,a);
  if(!DpQword(pciBase+0x114c8,&bound))return EFI_ACCESS_DENIED;
  DpField("pci-bus-bound-iommu=0x",bound);DpField(" equals-public-iommu=0x",bound==(UINTN)iommu);DpText("\r\n");
  UINT64 parent=RbLe(a+0xc0,8);
  if(parent==at || !DpNode(parent,rb,p))return EFI_COMPROMISED_DATA;
  DpNodeLog(parent,p);
  if(RbLe(p+0xd0,4)!=2 || RbLe(p+0xd8,4)!=0x00010100)return EFI_UNSUPPORTED;
  UINT64 count=0,list=0,seen[64];UINTN gpu=0,audioFound=0;
  if(!DpQword(parent+0xa70,&count) || !DpQword(parent+0xa78,&list))return EFI_ACCESS_DENIED;
  DpField("private-child-count=0x",count);DpField(" child-array=0x",list);DpText("\r\n");
  if(!count || count>64 || (list&7) || !DpRead(list,seen,(UINTN)count*8))return EFI_BAD_BUFFER_SIZE;
  EFI_STATUS result=EFI_SUCCESS;
  for(UINTN i=0;i<count;i++) {
    UINT64 child=seen[i];BOOLEAN duplicate=child==parent;
    for(UINTN j=0;j<i;j++)if(child==seen[j])duplicate=TRUE;
    if(duplicate || !DpNode(child,rb,c) || RbLe(c+0xc0,8)!=parent) {
      DpField("private-child-rejected=0x",child);DpText("\r\n");result=EFI_COMPROMISED_DATA;continue;
    }
    DpNodeLog(child,c);
    if(child==at)audioFound++;
    if(RbLe(c+0xd8,4)==0x01000000)gpu++;
  }
  DpField("private-gpu-records=0x",gpu);DpField(" private-audio-records=0x",audioFound);DpText("\r\n");
  return audioFound==1?result:EFI_COMPROMISED_DATA;
}

typedef struct {UINT64 table,root,dte[4],audio[4];UINT8 active;} DP_IOMMU;
static EFI_STATUS DpTables(UINT64 base,DP_IOMMU *info) {
  UINT8 data[0x60];
  if(!DpRead(base+0x6968,data,sizeof(data)))return EFI_ACCESS_DENIED;
  DpRaw("iommu-globals-6968",base+0x6968,data,sizeof(data));
  info->table=RbLe(data+0x10,8);info->root=RbLe(data+0x30,8);info->active=data[0x58];
  if(info->active!=1 || !DpRange(info->table,0x2040) || !DpRange(info->root,4096) ||
     (info->table&4095) || (info->root&4095))return EFI_NOT_READY;
  for(UINTN i=0;i<2;i++) {
    UINT8 d[32];UINT64 at=info->table+(0x100+i)*32;
    if(!DpRead(at,d,sizeof(d)))return EFI_ACCESS_DENIED;
    DpRaw(i?"iommu-dte-audio-0101":"iommu-dte-gpu-0100",at,d,sizeof(d));
    for(UINTN j=0;j<4;j++)if(!i)info->dte[j]=RbLe(d+j*8,8);else info->audio[j]=RbLe(d+j*8,8);
  }
  /* Only the observed firmware's mode-4 translation format is supported.
   * Software table contents are not proof of hardware activation or DMA. */
  if((info->dte[0]&3)!=3 || ((info->dte[0]>>9)&7)!=4 ||
     (info->dte[0]&0x000ffffffffff000ULL)!=info->root)return EFI_UNSUPPORTED;
  return EFI_SUCCESS;
}
/* DP1v2's DpWalk logged a sample and returned; DP1v3's DvLeaf (dma_probe.c)
 * is the same four-level walk and also hands back the leaf entry. */
static EFI_STATUS DpCommandOff(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io) {
  for(UINTN f=0;f<2;f++) {
    UINT16 c=0xffff;EFI_STATUS s=io->Pci.Read(io,EfiPciWidthUint16,EFI_PCI_ADDRESS(1,0,f,4),1,&c);
    if(s!=EFI_SUCCESS || c!=0)return EFI_NOT_READY;
  }
  return EFI_SUCCESS;
}
#include "observations.c"
static EFI_STATUS DpFindAudio(EFI_PCI_IO_PROTOCOL **audio,EFI_HANDLE *handle) {
  EFI_HANDLE *hs=NULL;UINTN n=0,matches=0;*audio=NULL;*handle=NULL;
  EFI_STATUS s=DpBs->LocateHandleBuffer(ByProtocol,&DpPciGuid,NULL,&n,&hs);
  if(s!=EFI_SUCCESS)return s;
  if(!hs || n>4096){if(hs)DpBs->FreePool(hs);return EFI_BAD_BUFFER_SIZE;}
  for(UINTN i=0;i<n;i++) {
    EFI_PCI_IO_PROTOCOL *p=NULL;UINTN seg,b,d,f;UINT32 cfg[16];
    if(DpBs->HandleProtocol(hs[i],&DpPciGuid,(VOID **)&p)!=EFI_SUCCESS || !p || !p->GetLocation || !p->Pci.Read)continue;
    if(p->GetLocation(p,&seg,&b,&d,&f)!=EFI_SUCCESS || seg || b!=1 || d || f!=1)continue;
    if(p->Pci.Read(p,EfiPciIoWidthUint32,0,16,cfg)!=EFI_SUCCESS || cfg[0]!=0x228b10de ||
       cfg[11]!=0x11141d05 || (cfg[1]&0xffff))continue;
    matches++;*audio=p;*handle=hs[i];
  }
  DpBs->FreePool(hs);return matches==1?EFI_SUCCESS:EFI_NOT_FOUND;
}
static EFI_STATUS DpFindRoot(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL **root) {
  EFI_HANDLE *hs=NULL;UINTN n=0,matches=0;*root=NULL;
  EFI_STATUS s=DpBs->LocateHandleBuffer(ByProtocol,&RootGuid,NULL,&n,&hs);
  if(s!=EFI_SUCCESS)return s;
  if(!hs || n>8){if(hs)DpBs->FreePool(hs);return EFI_BAD_BUFFER_SIZE;}
  for(UINTN i=0;i<n;i++) {
    EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *p=NULL;VOID *resources=NULL;UINT32 cfg[16];
    if(DpBs->HandleProtocol(hs[i],&RootGuid,(VOID **)&p)!=EFI_SUCCESS || !p || p->SegmentNumber || !p->Pci.Read || !p->Configuration)continue;
    if(p->Configuration(p,&resources)!=EFI_SUCCESS || !RbBusAllowed(resources,1))continue;
    if(p->Pci.Read(p,EfiPciWidthUint32,EFI_PCI_ADDRESS(1,0,0,0),16,cfg)!=EFI_SUCCESS ||
       cfg[0]!=0x249c10de || cfg[11]!=0x11141d05 || (cfg[1]&0xffff))continue;
    matches++;*root=p;
  }
  DpBs->FreePool(hs);return matches==1?EFI_SUCCESS:EFI_NOT_FOUND;
}
/* Same gates DP1v2 passed before its first mapping: public identity, every
 * executable byte of the three firmware images, the private GPU record, the
 * saved display policy, and the live device/table state. The caller has
 * already initialised the log; a failed write is never forgotten here. */
static EFI_STATUS DpPreamble(EFI_SYSTEM_TABLE *t,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL **root,EDKII_IOMMU_PROTOCOL **iommu) {
  DpObserveEnabled=DpStop=DpContextLost=FALSE;DpIommuBase=0;*root=NULL;*iommu=NULL;
  EFI_PCI_IO_PROTOCOL *audio=NULL;EFI_HANDLE handle=NULL;EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *r=NULL;
  EDKII_IOMMU_PROTOCOL *im=NULL;UINT64 pb=0,ib=0,rb=0;
  EFI_STATUS a=DpFindAudio(&audio,&handle),q=DpFindRoot(&r);
  DpResult("audio-identity-status=0x",a);DpResult("root-gpu-identity-status=0x",q);
  EFI_STATUS s=DpBs->LocateProtocol(&DpIommuGuid,NULL,(VOID **)&im);
  DpResult("iommu-locate-status=0x",s);
  if(q!=EFI_SUCCESS || s!=EFI_SUCCESS || !im || im->Revision!=0x10000)return EFI_NOT_READY;
  DpResult("initial-attribute-observations-status=0x",DpAttributes(r));
  if(a==EFI_SUCCESS) {
    a=DpImage((UINTN)audio->GetLocation,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&pb);
    if(a==EFI_SUCCESS && ((UINTN)audio->Map!=pb+0x1ca8 || (UINTN)audio->Unmap!=pb+0x1da8))a=EFI_COMPROMISED_DATA;
  }
  s=DpImage((UINTN)im->Map,0x4c58,IOMMU_IMAGE_SIZE,IOMMU_RVA,IommuCode,sizeof(IommuCode),&ib);
  if(s==EFI_SUCCESS && ((UINTN)im->SetAttribute!=ib+0x4bdc || (UINTN)im->Unmap!=ib+0x4ddc ||
      (UINTN)im->AllocateBuffer!=ib+0x4ec0 || (UINTN)im->FreeBuffer!=ib+0x4f4c))s=EFI_COMPROMISED_DATA;
  q=DpImage((UINTN)r->Map,0x2c34,ROOT_IMAGE_SIZE,ROOT_RVA,RootCode,sizeof(RootCode),&rb);
  if(q==EFI_SUCCESS && ((UINTN)r->Unmap!=rb+0x2ca8 || (UINTN)r->AllocateBuffer!=rb+0x2cd4 ||
       (UINTN)r->FreeBuffer!=rb+0x2d74))q=EFI_COMPROMISED_DATA;
  if(q==EFI_SUCCESS) {
    UINT64 bound=0;
    if(!DpQword(rb+0x6db0,&bound))q=EFI_ACCESS_DENIED;
    else {
      DpField("root-bound-iommu=0x",bound);DpField(" equals-public-iommu=0x",bound==(UINTN)im);DpText("\r\n");
      if(bound!=(UINTN)im)q=EFI_COMPROMISED_DATA;
    }
  }
  DpResult("pci-bus-code-match-status=0x",a);DpResult("iommu-code-match-status=0x",s);DpResult("root-code-match-status=0x",q);
  DpField("pci-bus-base=0x",pb);DpField(" iommu-base=0x",ib);DpField(" root-base=0x",rb);DpText("\r\n");
  if(a==EFI_SUCCESS && q==EFI_SUCCESS)a=DpTree(audio,handle,r,pb,im);
  DpResult("private-pci-tree-status=0x",a);
  /* Tree failure does not suppress independent, fully gated IOMMU work. */
  if(s!=EFI_SUCCESS || q!=EFI_SUCCESS)return EFI_UNSUPPORTED;
  DpSettings(t->RuntimeServices);
  DP_IOMMU info={0};s=DpTables(ib,&info);DpResult("iommu-tables-status=0x",s);
  if(s!=EFI_SUCCESS || DpLogStatus!=EFI_SUCCESS)return s!=EFI_SUCCESS?s:DpLogStatus;
  s=DpPciState(r,&DpInitialPci);DpResult("initial-pci-state-status=0x",s);
  if(s!=EFI_SUCCESS)return s;
  DpInitialTables=info;DpIommuBase=ib;DpObserveEnabled=TRUE;*root=r;*iommu=im;
  return DpLogStatus;
}
