// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
/* SPDX-License-Identifier: GPL-2.0-only
 * Host simulation; no hardware APIs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NULL
#include "root_bridge.c"
static int Checks,Scenario,Calls[3],Freed;
static UINT8 Resources[48];
static char Output[65536];static UINTN Used;
static EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL Io;
static EFI_BOOT_SERVICES Bs;static EFI_SYSTEM_TABLE Table;static EFI_FILE_PROTOCOL File;
static void Check(int ok,const char *label){Checks++;if(!ok){fprintf(stderr,"FAIL %s scenario=%d\n",label,Scenario);exit(1);}}
static EFI_STATUS EFIAPI Write(EFI_FILE_PROTOCOL *f,UINTN *n,VOID *data) {
  (void)f;
  if(Scenario==10 && Used>200){if(*n)(*n)--;return EFI_SUCCESS;}
  if(Used+*n>=sizeof(Output))abort();memcpy(Output+Used,data,*n);Used+=*n;Output[Used]=0;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Free(VOID *p){Freed++;free(p);return EFI_SUCCESS;}
static EFI_STATUS EFIAPI Locate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *g,VOID *key,UINTN *n,EFI_HANDLE **out) {
  (void)key;if(type!=ByProtocol || memcmp(g,&RootGuid,sizeof(*g)))abort();
  *n=Scenario==11?9:1;*out=malloc(*n*sizeof(**out));
  for(UINTN i=0;i<*n;i++)(*out)[i]=(VOID *)1;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Handle(EFI_HANDLE h,EFI_GUID *g,VOID **out) {
  if(h!=(VOID *)1 || memcmp(g,&RootGuid,sizeof(*g)))abort();*out=&Io;return EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Config(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,VOID **out) {
  (void)io;*out=Resources;return Scenario==9?EFI_UNSUPPORTED:EFI_SUCCESS;
}
static EFI_STATUS EFIAPI Read(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,
                              EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH width,UINT64 address,UINTN n,VOID *data) {
  (void)io;
  UINT32 at=(UINT32)(address&255);UINT64 target=address&~(UINT64)255;
  int index=target==EFI_PCI_ADDRESS(0,1,1,0)?0:
            target==EFI_PCI_ADDRESS(1,0,0,0)?1:
            target==EFI_PCI_ADDRESS(1,0,1,0)?2:-1;
  if(index<0 || width!=EfiPciWidthUint32 ||
     !((at==0 && (n==1 || n==16)) || (at==64 && n==48)))abort();
  Calls[index]++;memset(data,0,n*4);UINT32 *p=data;
  if(index==1 && Scenario==2)return EFI_DEVICE_ERROR;
  if(index==1 && Scenario==6 && at==64)return EFI_DEVICE_ERROR;
  if(index==1 && Scenario==12 && n==16)return EFI_DEVICE_ERROR;
  if(at==0) {
    p[0]=index==0?0x16341022:index==1?0x249c10de:0x228b10de;
    if(index==1 && Scenario==1)p[0]=0xffffffff;
    if(index==1 && Scenario==3)p[0]=0x12348086;
    if(n==16){p[2]=index==0?0x06040000:index==1?0x03000000:0x04030000;p[3]=index==0?0x00010000:0;
      if(index==1 && Scenario==4)p[2]=0x02000000;
      if(index==1 && Scenario==5)p[0]=0x249d10de;
      if(index==0)p[6]=0x00010100;
    }
  }
  return EFI_SUCCESS;
}
static void Range(UINT8 lo,UINT8 hi) {
  memset(Resources,0,sizeof(Resources));Resources[0]=0x8a;Resources[1]=43;Resources[3]=2;
  Resources[14]=lo;Resources[22]=hi;Resources[38]=(UINT8)(hi-lo+1);Resources[46]=0x79;
}
static EFI_STATUS Run(int scenario) {
  Scenario=scenario;Used=0;Output[0]=0;Freed=0;memset(Calls,0,sizeof(Calls));
  memset(&Io,0,sizeof(Io));memset(&Bs,0,sizeof(Bs));memset(&Table,0,sizeof(Table));memset(&File,0,sizeof(File));
  Range(scenario==8?1:0,1);
  Io.SegmentNumber=scenario==7?1:0;Io.Pci.Read=Read;Io.Configuration=Config;
  /* Mutation, MMIO and DMA callbacks deliberately absent. */
  Bs.LocateHandleBuffer=Locate;Bs.HandleProtocol=Handle;Bs.FreePool=Free;
  Table.BootServices=&Bs;File.Write=Write;
  return GuCaptureRootBridge(&Table,&File);
}
int main(void) {
  Range(0,1);Check(RbBusAllowed(Resources,0)&&RbBusAllowed(Resources,1),"bounded bus range accepted");
  Check(!RbBusAllowed(Resources,2),"outside range rejected");
  Check(!RbBusAllowed(NULL,0),"null resources rejected");
  Resources[1]=42;Check(!RbBusAllowed(Resources,0),"bad descriptor length rejected");
  Range(1,1);Resources[14]=2;Check(!RbBusAllowed(Resources,1),"reversed range rejected");
  Range(0,1);Resources[38]=0;Check(!RbBusAllowed(Resources,0),"zero range size rejected");
  Range(0,1);Resources[46]=0;Check(!RbBusAllowed(Resources,0),"unsupported termination rejected");
  Range(0,1);Resources[23]=1;Check(!RbBusAllowed(Resources,0),"bus above 255 rejected");
  Check(Run(0)==EFI_SUCCESS && Calls[0]==3 && Calls[1]==3 && Calls[2]==3 && Freed==1,"exact targets and read extents");
  Check(strstr(Output,"root-target-result=captured") && strstr(Output,"root-cfg-offset=0x00000000000000fc"),"full standard config captured");
  Check(Run(1)==EFI_SUCCESS && Calls[1]==1 && Calls[2]==3 && strstr(Output,"unavailable"),"absent GPU does not block audio");
  Check(Run(2)==EFI_SUCCESS && Calls[1]==1 && Calls[2]==3,"read error recorded without follow-on GPU reads");
  Check(Run(3)==EFI_SUCCESS && Calls[1]==1 && strstr(Output,"identity-mismatch"),"unknown endpoint not inspected");
  Check(Run(4)==EFI_SUCCESS && Calls[1]==2 && strstr(Output,"header-mismatch"),"wrong class stops capabilities");
  Check(Run(5)==EFI_SUCCESS && Calls[1]==2,"changing identity stops capabilities");
  Check(Run(6)==EFI_SUCCESS && strstr(Output,"capability-read-failed") && Calls[2]==3,"partial endpoint retained");
  Check(Run(7)==EFI_NOT_FOUND && Calls[0]+Calls[1]+Calls[2]==0 && Freed==1,"other segment untouched");
  Check(Run(8)==EFI_SUCCESS && Calls[0]==0 && Calls[1]==3 && Calls[2]==3,"out of resource range untouched");
  Check(Run(9)==EFI_NOT_READY && Calls[0]+Calls[1]+Calls[2]==0 && Freed==1,"resource query failure stops reads");
  Check(Run(10)==EFI_DEVICE_ERROR && Freed==1,"short output write stops capture and frees handles");
  Check(Run(11)==EFI_BAD_BUFFER_SIZE && Calls[0]+Calls[1]+Calls[2]==0 && Freed==1,"root count bounded");
  Check(Run(12)==EFI_SUCCESS && Calls[1]==2 && strstr(Output,"header-read-failed"),"failed header not decoded");
  printf("PASS root-bridge host checks: %d; no hardware mutation APIs supplied\n",Checks);return 0;
}
