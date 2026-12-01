/* SPDX-License-Identifier: GPL-2.0-only
 * Included after DP1v2 helpers. PCI configuration and public attribute reads only.
 * No private protocol callbacks, device permission grants or PCI/MMIO writes.
 */
typedef struct {UINT32 cfg[3][64];UINT16 pm[3];} DP_PCI_STATE;
static BOOLEAN DpObserveEnabled,DpStop,DpContextLost;
static UINT64 DpIommuBase;
static DP_PCI_STATE DpInitialPci;
static DP_IOMMU DpInitialTables;

static EFI_STATUS DpPm(const UINT8 *c,UINT16 *pm) {
  *pm=0xffff;
  if(!(RbLe(c+6,2)&0x10))return EFI_SUCCESS;
  UINT8 at=c[0x34],seen[256]={0};BOOLEAN found=FALSE;
  for(UINTN n=0;at && n<48;n++) {
    if(at<0x40 || at>0xfc || (at&3) || seen[at])return EFI_COMPROMISED_DATA;
    seen[at]=1;
    if(c[at]==1) {
      if(at>0xf8 || found)return EFI_COMPROMISED_DATA;
      *pm=(UINT16)RbLe(c+at+4,2)&3;found=TRUE;
    }
    at=c[at+1];
  }
  return at?EFI_COMPROMISED_DATA:EFI_SUCCESS;
}
static EFI_STATUS DpPciState(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,DP_PCI_STATE *out) {
  static const UINT8 bus[]={0,1,1},dev[]={1,0,0},fun[]={1,0,1};
  for(UINTN i=0;i<3;i++) {
    UINT64 addr=EFI_PCI_ADDRESS(bus[i],dev[i],fun[i],0);UINT32 id=0;
    EFI_STATUS s=io->Pci.Read(io,EfiPciWidthUint32,addr,1,&id);
    DpField("state-target=0x",i);DpField(" identity=0x",id);DpResult(" read-status=0x",s);
    if(s!=EFI_SUCCESS)return s;
    if((i==0 && (id&0xffff)!=0x1022) || (i==1 && id!=0x249c10de) || (i==2 && id!=0x228b10de))return EFI_NOT_FOUND;
    s=io->Pci.Read(io,EfiPciWidthUint32,addr,64,out->cfg[i]);
    DpResult("state-config-status=0x",s);if(s!=EFI_SUCCESS)return s;
    const UINT8 *c=(VOID *)out->cfg[i];UINT16 cls=(UINT16)(out->cfg[i][2]>>16);
    if(out->cfg[i][0]!=id || (c[0x0e]&0x7f)!=(i?0:1) ||
       (!i && cls!=0x0604) || (i==1 && cls!=0x0300 && cls!=0x0302) ||
       (i==2 && cls!=0x0403) || (i && out->cfg[i][11]!=0x11141d05))return EFI_COMPROMISED_DATA;
    s=DpPm(c,&out->pm[i]);if(s!=EFI_SUCCESS)return s;
    DpField("state-command=0x",RbLe(c+4,2));DpField(" pm-state=0x",out->pm[i]);DpText("\r\n");
    for(UINTN j=4;j<13;j++){DpField("state-config-offset=0x",j*4);DpField(" value=0x",out->cfg[i][j]);DpText("\r\n");}
    /* A PM capability, when present, must report D0. No transition is requested. */
    if((out->pm[i]!=0xffff && out->pm[i]!=0) || (i && RbLe(c+4,2)!=0))return EFI_NOT_READY;
  }
  return EFI_SUCCESS;
}
static BOOLEAN DpPciSame(const DP_PCI_STATE *a,const DP_PCI_STATE *b) {
  for(UINTN i=0;i<3;i++) {
    if(a->pm[i]!=b->pm[i] || a->cfg[i][0]!=b->cfg[i][0] || a->cfg[i][2]!=b->cfg[i][2] ||
       (a->cfg[i][1]&0xffff)!=(b->cfg[i][1]&0xffff))return FALSE;
    /* BARs/subsystem on endpoints; bus numbers/resource windows on bridge.
     * Status, PME, link-status and bridge secondary-status bits are volatile. */
    for(UINTN j=4;j<=12;j++) {
      UINT32 mask=(!i && j==7)?0xffff:0xffffffff;
      if((a->cfg[i][j]&mask)!=(b->cfg[i][j]&mask))return FALSE;
    }
  }
  return TRUE;
}
static BOOLEAN DpTableContextSame(const DP_IOMMU *a,const DP_IOMMU *b) {
  return a->table==b->table && a->root==b->root && a->active==b->active &&
    (a->dte[0]&0x000ffffffffff000ULL)==(b->dte[0]&0x000ffffffffff000ULL);
}
static BOOLEAN DpDteSame(const DP_IOMMU *a,const DP_IOMMU *b) {
  for(UINTN i=0;i<4;i++)if(a->dte[i]!=b->dte[i] || a->audio[i]!=b->audio[i])return FALSE;
  return TRUE;
}
static EFI_STATUS DpObserve(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *io,const char *phase,DP_IOMMU *now) {
  if(!DpObserveEnabled)return EFI_SUCCESS;
  DpText("observation-phase=");DpText(phase);DpText("\r\n");
  DP_PCI_STATE pci={0};EFI_STATUS p=DpPciState(io,&pci);
  BOOLEAN same=p==EFI_SUCCESS && DpPciSame(&DpInitialPci,&pci);
  DpField("pci-state-matches-entry=0x",same);DpText("\r\n");
  if(!same){DpStop=DpContextLost=TRUE;return p==EFI_SUCCESS?EFI_NOT_READY:p;}
  EFI_STATUS s=DpTables(DpIommuBase,now);DpResult("fresh-iommu-status=0x",s);
  if(s!=EFI_SUCCESS || !DpTableContextSame(&DpInitialTables,now)) {
    DpStop=DpContextLost=TRUE;return s==EFI_SUCCESS?EFI_NOT_READY:s;
  }
  BOOLEAN dteSame=DpDteSame(&DpInitialTables,now);
  DpField("gpu-audio-dtes-match-entry=0x",dteSame);DpText("\r\n");
  if(!dteSame){DpStop=TRUE;return EFI_NOT_READY;}
  if(DpLogStatus!=EFI_SUCCESS)DpStop=TRUE;
  return DpLogStatus;
}
/* Locate only public handles. Never invoke the interface embedded in a
 * firmware-private record that has no validated public protocol instance. */
static EFI_STATUS DpAttributes(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *root) {
  UINT64 supported=0,current=0;EFI_STATUS s=EFI_UNSUPPORTED;
  if(root->GetAttributes)s=root->GetAttributes(root,&supported,&current);
  DpResult("root-attribute-query-status=0x",s);
  if(s==EFI_SUCCESS){DpField("root-supported=0x",supported);DpField(" current=0x",current);DpText("\r\n");}
  EFI_HANDLE *hs=NULL;UINTN count=0,matches[3]={0};
  s=DpBs->LocateHandleBuffer(ByProtocol,&DpPciGuid,NULL,&count,&hs);
  DpResult("attribute-handle-enumeration-status=0x",s);
  if(s!=EFI_SUCCESS)return s;
  if(!hs || count>4096){if(hs)DpBs->FreePool(hs);return EFI_BAD_BUFFER_SIZE;}
  EFI_STATUS result=EFI_SUCCESS;
  for(UINTN i=0;i<count && DpLogStatus==EFI_SUCCESS;i++) {
    EFI_PCI_IO_PROTOCOL *p=NULL;UINTN seg=0,b=0,d=0,f=0;
    s=DpBs->HandleProtocol(hs[i],&DpPciGuid,(VOID **)&p);
    if(s!=EFI_SUCCESS || !p || !p->GetLocation || !p->Pci.Read)continue;
    s=p->GetLocation(p,&seg,&b,&d,&f);if(s!=EFI_SUCCESS || seg)continue;
    UINTN target=3;
    if(b==0 && d==1 && f==1)target=0;
    if(b==1 && d==0 && f<2)target=f+1;
    if(target==3)continue;
    matches[target]++;UINT32 cfg[2]={0};
    s=p->Pci.Read(p,EfiPciIoWidthUint32,0,2,cfg);
    DpField("attribute-target=0x",target);DpField(" public-handle=0x",(UINTN)hs[i]);DpResult(" config-status=0x",s);
    if(s!=EFI_SUCCESS || (!target && (cfg[0]&0xffff)!=0x1022) ||
       (target==1 && cfg[0]!=0x249c10de) || (target==2 && cfg[0]!=0x228b10de)) {
      result=EFI_NOT_READY;continue;
    }
    if(!p->Attributes){DpText("attributes-unavailable=1\r\n");continue;}
    supported=current=0;
    EFI_STATUS a=p->Attributes(p,EfiPciIoAttributeOperationSupported,0,&supported);
    EFI_STATUS g=p->Attributes(p,EfiPciIoAttributeOperationGet,0,&current);
    DpResult("attribute-supported-status=0x",a);DpResult("attribute-get-status=0x",g);
    if(a!=EFI_SUCCESS || g!=EFI_SUCCESS){result=EFI_NOT_READY;continue;}
    UINT64 command=cfg[1]&7,decoded=((current&EFI_PCI_IO_ATTRIBUTE_IO)?1:0)|
      ((current&EFI_PCI_IO_ATTRIBUTE_MEMORY)?2:0)|((current&EFI_PCI_IO_ATTRIBUTE_BUS_MASTER)?4:0);
    DpField("attribute-supported=0x",supported);DpField(" current=0x",current);
    DpField(" command-low3=0x",command);DpField(" cached-low3=0x",decoded);
    DpField(" cache-command-match=0x",command==decoded);DpText("\r\n");
  }
  DpBs->FreePool(hs);
  for(UINTN i=0;i<3;i++){DpField("attribute-target=0x",i);DpField(" public-matches=0x",matches[i]);DpText("\r\n");if(matches[i]>1)result=EFI_COMPROMISED_DATA;}
  return DpLogStatus!=EFI_SUCCESS?DpLogStatus:result;
}
/* Selected saved settings only. Offsets/sizes come from IFR extracted from
 * the user's exact N161A15 image, not from another laptop's menu dump.
 * A matching size does not prove the value is honored by this boot's policy.
 * Variable absence/size mismatch is logged, never replaced by a default. */
static VOID DpSettings(EFI_RUNTIME_SERVICES *rt) {
  static EFI_GUID guids[]={
    {0xec87d643,0xeba4,0x4bb5,{0xa1,0xe5,0x3f,0x3e,0x36,0xb2,0x0d,0xa9}},
    {0xaca9f304,0x21e2,0x4852,{0x98,0x75,0x7f,0xf4,0x88,0x1d,0x67,0xa5}},
    {0x3a997502,0x647a,0x4c82,{0x99,0x8e,0x52,0xef,0x94,0x86,0xa2,0x47}},
    {0xa339d746,0xf678,0x49b3,{0x9f,0xc7,0x54,0xce,0x0f,0x9d,0xf2,0x26}}};
  static CHAR16 *names[]={L"Setup",L"PCI_COMMON",L"AmdSetup",L"AMD_PBS_SETUP"};
  static const char *labels[]={"Setup","PCI_COMMON","AmdSetup","AMD_PBS_SETUP"};
  static const UINTN sizes[]={0x1a7,8,0x5a8,0x88};
  static const UINT16 offsets[][12]={{1,3,0x1a4},{3,4,5,6},{0xc9,0x14d,0x1a7},
    {4,5,6,0x2e,0x3e,0x40,0x5c,0x5d,0x62,0x68,0x69,0x6a}};
  static const UINTN counts[]={3,4,3,12};static UINT8 data[2048];
  if(!rt || !rt->GetVariable){DpText("settings-get-variable-unavailable=1\r\n");return;}
  for(UINTN i=0;i<4 && DpLogStatus==EFI_SUCCESS;i++) {
    UINTN n=sizeof(data);UINT32 attrs=0;
    EFI_STATUS s=rt->GetVariable(names[i],&guids[i],&attrs,&n,data);
    DpText("saved-settings-variable=");DpText(labels[i]);DpField(" bytes=0x",n);
    DpField(" attributes=0x",attrs);DpResult(" status=0x",s);
    if(s!=EFI_SUCCESS || n!=sizes[i]){DpText("saved-settings-decode-skipped=1\r\n");continue;}
    for(UINTN j=0;j<counts[i];j++) {
      DpField("saved-setting-offset=0x",offsets[i][j]);DpField(" byte=0x",data[offsets[i][j]]);DpText("\r\n");
    }
  }
}
