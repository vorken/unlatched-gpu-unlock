/* SPDX-License-Identifier: GPL-2.0-only
 * Read-only PCI configuration through firmware root-bridge interfaces.
 * Fixed segment 0 targets from DIAG000; no bus scan, writes, MMIO or DMA.
 */
#include <Uefi.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/SimpleFileSystem.h>

static EFI_GUID RootGuid=EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_GUID;
static EFI_STATUS RbText(EFI_FILE_PROTOCOL *f,const char *s) {
  UINTN n=0;while(s[n])n++;
  UINTN written=n;EFI_STATUS status=f->Write(f,&written,(VOID *)s);
  return status==EFI_SUCCESS && written!=n?EFI_DEVICE_ERROR:status;
}
static EFI_STATUS RbField(EFI_FILE_PROTOCOL *f,const char *name,UINT64 value) {
  char s[17];for(UINTN i=0;i<16;i++)s[i]="0123456789abcdef"[(value>>((15-i)*4))&15];
  s[16]=0;EFI_STATUS status=RbText(f,name);return status==EFI_SUCCESS?RbText(f,s):status;
}
static UINT64 RbLe(const UINT8 *p,UINTN n) {
  UINT64 v=0;for(UINTN i=0;i<n;i++)v|=(UINT64)p[i]<<(8*i);return v;
}
/* Configuration() returns firmware-owned ACPI resource descriptors. Bound
 * traversal; only QWORD bus ranges are supported. Never free this pointer.
 * The pointer itself is trusted as a firmware interface, like GOP pointers.
 */
static BOOLEAN RbBusAllowed(const UINT8 *p,UINT8 bus) {
  if(!p)return FALSE;
  UINTN at=0;BOOLEAN found=FALSE;
  for(UINTN i=0;i<32 && at<4096;i++) {
    UINT8 type=p[at];
    if(type==0x79)return at+2<=4096 && found;
    if(!(type&0x80))return FALSE;
    if(at+3>4096)return FALSE;
    UINTN len=(UINTN)RbLe(p+at+1,2),total=len+3;
    if(total>4096-at)return FALSE;
    if(type==0x8a) {
      if(len!=43)return FALSE;
      if(p[at+3]==2) {
        UINT64 min=RbLe(p+at+14,8),max=RbLe(p+at+22,8);
        UINT64 size=RbLe(p+at+38,8);
        if(min>max || max>255 || !size || size>max-min+1)return FALSE;
        if(bus>=min && bus<=max)found=TRUE;
      }
    }
    at+=total;
  }
  return FALSE;
}
/* Logging errors stop capture; PCI read errors are recorded per target and
 * do not suppress subsequent targets. A complete session is not GPU success.
 */
#define RB_DO(x) do { EFI_STATUS rb_s=(x);if(rb_s!=EFI_SUCCESS)return rb_s; } while(0)
static EFI_STATUS RbTarget(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,EFI_FILE_PROTOCOL *f,
                           UINT8 bus,UINT8 dev,UINT8 fun,UINT32 expected) {
  UINT64 address=EFI_PCI_ADDRESS(bus,dev,fun,0);
  UINT32 cfg[64]={0};
  RB_DO(RbText(f,"root-target"));RB_DO(RbField(f," bus=0x",bus));
  RB_DO(RbField(f," device=0x",dev));RB_DO(RbField(f," function=0x",fun));
  RB_DO(RbText(f,"\r\n"));
  EFI_STATUS s=io->Pci.Read(io,EfiPciWidthUint32,address,1,cfg);
  RB_DO(RbField(f,"root-id-status=0x",s));RB_DO(RbField(f," value=0x",cfg[0]));
  RB_DO(RbText(f,"\r\n"));
  if(s!=EFI_SUCCESS || cfg[0]==0 || (cfg[0]&0xffff)==0xffff)
    return RbText(f,"root-target-result=unavailable\r\n");
  /* Bridge: AMD only; endpoint: exact expected NVIDIA device ID. */
  if((expected && cfg[0]!=expected) || (!expected && (cfg[0]&0xffff)!=0x1022))
    return RbText(f,"root-target-result=identity-mismatch; no further reads\r\n");
  UINT32 id=cfg[0];
  s=io->Pci.Read(io,EfiPciWidthUint32,address,16,cfg);
  RB_DO(RbField(f,"root-header-status=0x",s));RB_DO(RbText(f,"\r\n"));
  if(s!=EFI_SUCCESS)return RbText(f,"root-target-result=header-read-failed\r\n");
  for(UINTN j=0;j<16;j++) {
    RB_DO(RbField(f,"root-cfg-offset=0x",j*4));RB_DO(RbField(f," value=0x",cfg[j]));
    RB_DO(RbText(f,"\r\n"));
  }
  UINT32 cls=cfg[2]>>16;UINT32 ht=(cfg[3]>>16)&0x7f;
  if(cfg[0]!=id || (expected==0 && (cls!=0x0604 || ht!=1)) ||
     (expected==0x249c10de && (cls!=0x0300 && cls!=0x0302)) ||
     (expected==0x228b10de && cls!=0x0403) || (expected && ht!=0))
    return RbText(f,"root-target-result=header-mismatch; no capability reads\r\n");
  s=io->Pci.Read(io,EfiPciWidthUint32,address+64,48,cfg+16);
  RB_DO(RbField(f,"root-capability-status=0x",s));RB_DO(RbText(f,"\r\n"));
  if(s!=EFI_SUCCESS)return RbText(f,"root-target-result=capability-read-failed\r\n");
  for(UINTN j=16;j<64;j++) {
    RB_DO(RbField(f,"root-cfg-offset=0x",j*4));RB_DO(RbField(f," value=0x",cfg[j]));
    RB_DO(RbText(f,"\r\n"));
  }
  return RbText(f,"root-target-result=captured\r\n");
}
EFI_STATUS GuCaptureRootBridge(EFI_SYSTEM_TABLE *t,EFI_FILE_PROTOCOL *f) {
  EFI_HANDLE *handles=NULL;UINTN count=0;
  RB_DO(RbText(f,"root-bridge-v1 fixed-targets=0000:00:01.1,0000:01:00.0,0000:01:00.1\r\n"));
  EFI_STATUS s=t->BootServices->LocateHandleBuffer(ByProtocol,&RootGuid,NULL,&count,&handles);
  if(s!=EFI_SUCCESS)return s;
  if(!handles || !count || count>8){if(handles)t->BootServices->FreePool(handles);return EFI_BAD_BUFFER_SIZE;}
  EFI_STATUS result=EFI_SUCCESS;UINTN reads=0;
  for(UINTN i=0;i<count && result==EFI_SUCCESS;i++) {
    EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io=NULL;VOID *resources=NULL;
    s=t->BootServices->HandleProtocol(handles[i],&RootGuid,(VOID **)&io);
    result=RbField(f,"root-handle=0x",(UINTN)handles[i]);
    if(result==EFI_SUCCESS)result=RbField(f," status=0x",s);
    if(result==EFI_SUCCESS)result=RbText(f,"\r\n");
    if(result!=EFI_SUCCESS)break;
    if(s!=EFI_SUCCESS || !io || !io->Pci.Read || !io->Configuration){result=EFI_NOT_READY;break;}
    result=RbField(f,"root-segment=0x",io->SegmentNumber);
    if(result==EFI_SUCCESS)result=RbText(f,"\r\n");
    if(result!=EFI_SUCCESS)break;
    if(io->SegmentNumber!=0)continue;
    s=io->Configuration(io,&resources);
    result=RbField(f,"root-resource-status=0x",s);
    if(result==EFI_SUCCESS)result=RbText(f,"\r\n");
    if(result!=EFI_SUCCESS)break;
    if(s!=EFI_SUCCESS || !resources){result=EFI_NOT_READY;break;}
    const UINT8 buses[]={0,1,1},devs[]={1,0,0},funs[]={1,0,1};
    const UINT32 ids[]={0,0x249c10de,0x228b10de};
    for(UINTN j=0;j<3 && result==EFI_SUCCESS;j++) {
      if(!RbBusAllowed(resources,buses[j])) {
        result=RbField(f,"root-skipped-bus=0x",buses[j]);
        if(result==EFI_SUCCESS)result=RbText(f," reason=not-in-supported-resource-range\r\n");
        continue;
      }
      reads++;result=RbTarget(io,f,buses[j],devs[j],funs[j],ids[j]);
    }
  }
  t->BootServices->FreePool(handles);
  return result!=EFI_SUCCESS?result:reads?EFI_SUCCESS:EFI_NOT_FOUND;
}
