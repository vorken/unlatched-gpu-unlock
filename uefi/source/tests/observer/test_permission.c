// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
/* SPDX-License-Identifier: GPL-2.0-only
 * Host mocks only; no device access.
 * DP1v3 keeps DP1v2's reader, image fingerprint, private-tree, table and
 * observation helpers unchanged; their checks are repeated here. The single
 * mapping and every write path are covered by test_dma_probe.c.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NULL
#include "permission_probe.c"

static UINT8 Arena[512*1024] __attribute__((aligned(4096)));
static UINT8 Img[128*1024] __attribute__((aligned(4096)));
static EFI_MEMORY_DESCRIPTOR Descs[8];static UINTN DescCount;
static EFI_BOOT_SERVICES Bs;static EFI_FILE_PROTOCOL File;
static EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL Root;
static EFI_LOADED_IMAGE_PROTOCOL Image;
static DP_IOMMU Info;
static char Output[600000];static UINTN Used,Checks,WriteCalls,FailWrite,MapCalls,FailMapRead;
static int Scenario;
static UINTN TableUsed;
static UINT32 ObservedConfig[3][64];static EFI_PCI_IO_PROTOCOL Native;
static UINTN AttributeCalls,ObservedReads;static UINT32 NativeFunction;
static UINTN VariableCalls;static int VariableScenario;
static VOID Check(BOOLEAN ok,const char *message){Checks++;if(!ok){fprintf(stderr,"FAIL %s scenario=%d\n",message,Scenario);exit(1);}}
static VOID Store(UINT8 *p,UINTN offset,UINT64 v,UINTN n){for(UINTN i=0;i<n;i++)p[offset+i]=(UINT8)(v>>(8*i));}
static VOID AddRegion(VOID *p,UINTN n,UINT32 type){EFI_MEMORY_DESCRIPTOR *d=&Descs[DescCount++];memset(d,0,sizeof(*d));d->Type=type;d->PhysicalStart=(UINTN)p;d->NumberOfPages=(n+4095)/4096;}
static EFI_STATUS EFIAPI MemoryMap(UINTN *n,EFI_MEMORY_DESCRIPTOR *d,UINTN *key,UINTN *size,UINT32 *ver){
  MapCalls++;if(FailMapRead && MapCalls==FailMapRead)return EFI_DEVICE_ERROR;
  if(*n<DescCount*sizeof(*d))return EFI_BUFFER_TOO_SMALL;
  *n=DescCount*sizeof(*d);*size=sizeof(*d);*ver=1;*key=0;memcpy(d,Descs,*n);return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Write(EFI_FILE_PROTOCOL *f,UINTN *n,VOID *p){
  (void)f;WriteCalls++;if(FailWrite && WriteCalls==FailWrite)return EFI_DEVICE_ERROR;
  if(Used+*n>=sizeof(Output))abort();memcpy(Output+Used,p,*n);Used+=*n;Output[Used]=0;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Flush(EFI_FILE_PROTOCOL *f){(void)f;return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Free(VOID *p){free(p);return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Locate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *g,VOID *key,UINTN *n,EFI_HANDLE **hs){
  (void)type;(void)key;
  if(Scenario>=30 && !memcmp(g,&DpPciGuid,sizeof(*g))){*n=1;*hs=malloc(sizeof(**hs));(*hs)[0]=(VOID *)2;return EFI_SUCCESS;}
  if(memcmp(g,&DpImageGuid,sizeof(*g)))return EFI_NOT_FOUND;
  *n=Scenario==20?2:1;*hs=malloc(*n*sizeof(**hs));for(UINTN i=0;i<*n;i++)(*hs)[i]=(VOID *)1;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Handle(EFI_HANDLE h,EFI_GUID *g,VOID **p){
  if(Scenario>=30 && h==(VOID *)2 && !memcmp(g,&DpPciGuid,sizeof(*g))){*p=&Native;return EFI_SUCCESS;}
  if(memcmp(g,&DpImageGuid,sizeof(*g)))return EFI_NOT_FOUND;
  *p=&Image;return EFI_SUCCESS;
}
static UINT64 *NewTable(VOID){if(TableUsed+4096>400*1024)abort();UINT64 *p=(VOID *)(Arena+TableUsed);TableUsed+=4096;memset(p,0,4096);return p;}
static EFI_STATUS EFIAPI Config(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH width,UINT64 addr,UINTN n,VOID *p){
  (void)io;
  if(Scenario>=30 && width==EfiPciWidthUint32 && (n==1 || n==64)) {
    UINTN i=addr==EFI_PCI_ADDRESS(0,1,1,0)?0:addr==EFI_PCI_ADDRESS(1,0,0,0)?1:addr==EFI_PCI_ADDRESS(1,0,1,0)?2:3;
    if(i==3)abort();ObservedReads++;
    if(Scenario==35)return EFI_DEVICE_ERROR;
    memcpy(p,ObservedConfig[i],n*4);
    return EFI_SUCCESS;
  }
  abort();
}
static VOID Reset(int scenario){
  Scenario=scenario;Used=0;Output[0]=0;WriteCalls=FailWrite=MapCalls=FailMapRead=0;DpBytesLogged=0;
  DpObserveEnabled=DpStop=DpContextLost=FALSE;DpIommuBase=0;ObservedReads=AttributeCalls=0;NativeFunction=1;
  TableUsed=0;
  memset(Arena,0,sizeof(Arena));memset(Img,0,sizeof(Img));memset(&Bs,0,sizeof(Bs));memset(&Root,0,sizeof(Root));
  memset(&Image,0,sizeof(Image));memset(&Native,0,sizeof(Native));DescCount=0;AddRegion(Arena,sizeof(Arena),EfiBootServicesData);AddRegion(Img,sizeof(Img),EfiBootServicesCode);
  Bs.GetMemoryMap=MemoryMap;Bs.LocateHandleBuffer=Locate;Bs.HandleProtocol=Handle;Bs.FreePool=Free;
  File.Write=Write;File.Flush=Flush;DpBs=&Bs;DpLog=&File;DpLogStatus=EFI_SUCCESS;
  Root.Pci.Read=Config;
  Info.root=(UINTN)NewTable();Info.dte[0]=Info.root|(3ULL<<61)|(4<<9)|3;
  Info.active=1;Info.table=(UINTN)(Arena+440*1024);
  Image.ImageBase=Img;Image.ImageSize=PCIBUS_IMAGE_SIZE;
}
static EFI_STATUS EFIAPI Location(EFI_PCI_IO_PROTOCOL *p,UINTN *seg,UINTN *bus,UINTN *dev,UINTN *fun){(void)p;*seg=0;*bus=1;*dev=0;*fun=NativeFunction;return EFI_SUCCESS;}
static EFI_STATUS EFIAPI NativeRead(EFI_PCI_IO_PROTOCOL *p,EFI_PCI_IO_PROTOCOL_WIDTH w,UINT32 at,UINTN n,VOID *out){(void)p;if(w!=EfiPciIoWidthUint32 || at || n!=2)abort();if(Scenario==40)return EFI_DEVICE_ERROR;memcpy(out,ObservedConfig[NativeFunction+1],8);return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Attributes(EFI_PCI_IO_PROTOCOL *p,EFI_PCI_IO_PROTOCOL_ATTRIBUTE_OPERATION op,UINT64 attrs,UINT64 *out){
  (void)p;if(attrs || (op!=EfiPciIoAttributeOperationGet && op!=EfiPciIoAttributeOperationSupported))abort();AttributeCalls++;
  if(Scenario==39)return EFI_DEVICE_ERROR;*out=op==EfiPciIoAttributeOperationSupported?0x700:EFI_PCI_IO_ATTRIBUTE_MEMORY;return EFI_SUCCESS;
}
static VOID EnableObservations(VOID){
  memset(ObservedConfig,0,sizeof(ObservedConfig));
  ObservedConfig[0][0]=0x16341022;ObservedConfig[0][2]=0x06040000;ObservedConfig[0][3]=0x10000;ObservedConfig[0][1]=7;
  for(UINTN i=1;i<3;i++) {
    ObservedConfig[i][0]=i==1?0x249c10de:0x228b10de;ObservedConfig[i][2]=i==1?0x030000a1:0x040300a1;
    ObservedConfig[i][11]=0x11141d05;ObservedConfig[i][1]=0x100000;
    Store((VOID *)ObservedConfig[i],0x34,0x40,1);Store((VOID *)ObservedConfig[i],0x40,1,1);
  }
  Store(Img,0x6978,Info.table,8);Store(Img,0x6998,Info.root,8);Store(Img,0x69c0,1,1);
  Store((VOID *)(UINTN)Info.table,0x2000,Info.dte[0],8);Store((VOID *)(UINTN)Info.table,0x2020,Info.dte[0],8);
  DpIommuBase=(UINTN)Img;
  Check(DpTables(DpIommuBase,&DpInitialTables)==EFI_SUCCESS,"initial live table snapshot");
  Check(DpPciState(&Root,&DpInitialPci)==EFI_SUCCESS,"initial three-device state");
  DpObserveEnabled=TRUE;Native.GetLocation=Location;Native.Pci.Read=NativeRead;Native.Attributes=Attributes;
}
static EFI_STATUS EFIAPI SettingsGet(CHAR16 *name,EFI_GUID *guid,UINT32 *attrs,UINTN *n,VOID *data){
  static const UINT32 expected[]={0xec87d643,0xaca9f304,0x3a997502,0xa339d746};
  static const UINTN sizes[]={0x1a7,8,0x5a8,0x88};
  if(VariableCalls>=4 || guid->Data1!=expected[VariableCalls] || !name || *n!=2048)abort();
  *n=sizes[VariableCalls++];*attrs=7;
  if(VariableScenario==1)return EFI_NOT_FOUND;
  if(VariableScenario==2){*n=4096;return EFI_BUFFER_TOO_SMALL;}
  if(VariableScenario==3)(*n)--;
  memset(data,0xa5,*n);return EFI_SUCCESS;
}
static VOID Node(UINT8 *p,UINTN kind,UINT64 bdf,UINT64 parent){
  Store(p,0xa8,(UINTN)p,8);Store(p,0xb8,(UINTN)&Root,8);Store(p,0xc0,parent,8);
  Store(p,0xd0,kind,4);Store(p,0xd8,bdf,8);Store(p,0x2f0,0x24494350494d4124ULL,8);
}
int main(void){
  UINT64 out=0,base=0;
  /* Used by dma_probe.c only; named so the compiler keeps them in this model. */
  (void)DpCommandOff;(void)DpObserve;(void)DpPreamble;
  Reset(0);Check(DpRead((UINTN)Arena,&out,8),"allocated RAM allowed");
  Descs[0].Type=EfiMemoryMappedIO;Check(!DpRead((UINTN)Arena,&out,8),"MMIO refused");
  Descs[0].Type=EfiConventionalMemory;Check(!DpRead((UINTN)Arena,&out,8),"free RAM refused");
  Descs[0].Type=EfiBootServicesData;Descs[0].Attribute=EFI_MEMORY_RP;Check(!DpRead((UINTN)Arena,&out,8),"RP refused");
  Descs[0].Attribute=0;Descs[2]=Descs[0];DescCount=3;Check(!DpRead((UINTN)Arena,&out,8),"overlap refused");
  DescCount=2;Check(!DpRead(~0ULL-3,&out,8),"overflow refused");Check(!DpRead(0,&out,8),"null refused");
  Check(!DpRead((UINTN)Arena+sizeof(Arena)-4,&out,8),"descriptor boundary refused");
  FailMapRead=MapCalls+1;Check(!DpRead((UINTN)Arena,&out,8),"memory-map failure prevents read");
  Reset(0);memcpy(Img+PCIBUS_RVA,PciBusCode,sizeof(PciBusCode));
  Check(DpImage((UINTN)Img+0x1e5c,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&base)==EFI_SUCCESS && base==(UINTN)Img,"whole-code match");
  Img[PCIBUS_RVA+sizeof(PciBusCode)-1]^=1;
  Check(DpImage((UINTN)Img+0x1e5c,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&base)==EFI_COMPROMISED_DATA && !base,"last code byte mismatch gates private reads");
  Scenario=20;Check(DpImage((UINTN)Img+0x1e5c,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&base)==EFI_NOT_FOUND,"duplicate loaded-image identity refused");
  Reset(0);UINT8 *audio=Arena+4096,*parent=Arena+8192,*gpu=Arena+16384;UINT64 list=(UINTN)(Arena+20000);
  Node(audio,5,0x01000100,(UINTN)parent);Node(parent,2,0x00010100,0);Node(gpu,5,0x01000000,(UINTN)parent);
  Store(audio,0xe0,123,8);Store(parent,0xa70,2,8);Store(parent,0xa78,list,8);Store((VOID *)(UINTN)list,0,(UINTN)audio,8);Store((VOID *)(UINTN)list,8,(UINTN)gpu,8);
  Check(DpTree((VOID *)audio,(VOID *)123,&Root,(UINTN)Img,NULL)==EFI_SUCCESS && strstr(Output,"private-gpu-records=0x0000000000000001"),"unpublished GPU private record found");
  Store((VOID *)(UINTN)list,8,(UINTN)parent,8);Check(DpTree((VOID *)audio,(VOID *)123,&Root,(UINTN)Img,NULL)==EFI_COMPROMISED_DATA,"parent cycle rejected");
  Store(parent,0xa70,65,8);Check(DpTree((VOID *)audio,(VOID *)123,&Root,(UINTN)Img,NULL)==EFI_BAD_BUFFER_SIZE,"child count cap");
  Reset(0);DP_IOMMU captured={0};
  Store(Img,0x6978,Info.table,8);Store(Img,0x6998,Info.root,8);Store(Img,0x69c0,1,1);
  Store((VOID *)(UINTN)Info.table,0x2000,Info.dte[0],8);Store((VOID *)(UINTN)Info.table,0x2020,Info.dte[0],8);
  Check(DpTables((UINTN)Img,&captured)==EFI_SUCCESS && captured.root==Info.root,"IOMMU global/DTE layout");
  Store(Img,0x69c0,0,1);Check(DpTables((UINTN)Img,&captured)==EFI_NOT_READY,"inactive IOMMU gated");
  Store(Img,0x69c0,1,1);Store(Img,0x6978,~0ULL-0x1000,8);
  Check(DpTables((UINTN)Img,&captured)==EFI_NOT_READY,"device table address overflow gated");
  Store(Img,0x6978,Info.table,8);Store((VOID *)(UINTN)Info.table,0x2000,Info.dte[0]^(1ULL<<9),8);
  Check(DpTables((UINTN)Img,&captured)==EFI_UNSUPPORTED,"unreviewed DTE translation mode gated");
  Reset(0);memcpy(Img+IOMMU_RVA,IommuCode,sizeof(IommuCode));Image.ImageSize=IOMMU_IMAGE_SIZE;
  Check(DpImage((UINTN)Img+0x4c58,0x4c58,IOMMU_IMAGE_SIZE,IOMMU_RVA,IommuCode,sizeof(IommuCode),&base)==EFI_SUCCESS,"IOMMU code profile matches");
  Reset(0);memcpy(Img+ROOT_RVA,RootCode,sizeof(RootCode));Image.ImageSize=ROOT_IMAGE_SIZE;
  Check(DpImage((UINTN)Img+0x2c34,0x2c34,ROOT_IMAGE_SIZE,ROOT_RVA,RootCode,sizeof(RootCode),&base)==EFI_SUCCESS,"root code profile matches");
  Reset(0);memcpy(Img+PCIBUS_RVA,PciBusCode,sizeof(PciBusCode));Image.ImageSize=PCIBUS_IMAGE_SIZE;
  (void)DpImage((UINTN)Img+0x1e5c,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&base);UINTN reads=MapCalls;
  for(UINTN i=1;i<=reads;i++) {
    Reset(0);memcpy(Img+PCIBUS_RVA,PciBusCode,sizeof(PciBusCode));Image.ImageSize=PCIBUS_IMAGE_SIZE;FailMapRead=i;
    Check(DpImage((UINTN)Img+0x1e5c,0x1e5c,PCIBUS_IMAGE_SIZE,PCIBUS_RVA,PciBusCode,sizeof(PciBusCode),&base)==EFI_ACCESS_DENIED && !base,"each code read failure gates the profile");
  }
  Reset(30);EnableObservations();
  Check(ObservedReads>=6,"three devices read twice for the entry snapshot");
  Check(DpAttributes(&Root)==EFI_SUCCESS && AttributeCalls==2 && strstr(Output,"cache-command-match=0x0000000000000000"),"read-only attribute discrepancy recorded");
  NativeFunction=0;Check(DpAttributes(&Root)==EFI_SUCCESS && AttributeCalls==4,"newly published GPU handle observed");
  Reset(30);EnableObservations();Scenario=39;
  Check(DpAttributes(&Root)!=EFI_SUCCESS && AttributeCalls==2,"attribute query errors logged");
  Scenario=40;AttributeCalls=0;
  Check(DpAttributes(&Root)!=EFI_SUCCESS && !AttributeCalls,"failed native config read suppresses attribute calls");
  Reset(30);EnableObservations();UINT16 pm=0;
  Store((VOID *)ObservedConfig[1],0x41,0x40,1);
  Check(DpPm((VOID *)ObservedConfig[1],&pm)==EFI_COMPROMISED_DATA,"PM capability cycle rejected");
  Reset(30);EnableObservations();Store((VOID *)ObservedConfig[1],0x34,0xfc,1);Store((VOID *)ObservedConfig[1],0xfc,1,1);
  Check(DpPm((VOID *)ObservedConfig[1],&pm)==EFI_COMPROMISED_DATA,"PMCSR out-of-bounds refused");
  Reset(30);EnableObservations();
  Check(DpPciSame(&DpInitialPci,&DpInitialPci),"state compares equal to itself");
  DP_PCI_STATE moved=DpInitialPci;moved.cfg[1][4]^=0x1000;
  Check(!DpPciSame(&DpInitialPci,&moved),"changed BAR0 is a changed state");
  moved=DpInitialPci;moved.cfg[1][1]^=0x80000000;   /* status bit only */
  Check(DpPciSame(&DpInitialPci,&moved),"volatile status excluded from equality");
  for(int sc=0;sc<4;sc++) {
    Reset(0);VariableScenario=sc;VariableCalls=0;EFI_RUNTIME_SERVICES rt={0};rt.GetVariable=SettingsGet;DpSettings(&rt);
    Check(VariableCalls==4,"exactly four bounded settings reads");
    Check(sc?(strstr(Output,"saved-settings-decode-skipped=1") && !strstr(Output,"saved-setting-offset=")):(strstr(Output,"saved-setting-offset=")!=NULL),"settings absence and wrong sizes never decoded");
  }
  printf("PASS permission-probe host checks: %llu\n",(unsigned long long)Checks);return 0;
}
