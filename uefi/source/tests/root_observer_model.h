// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
/* Host boundary only: production builds include the exact DP1v3r6 observer. */
#pragma once
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/GraphicsOutput.h>
#include "../observer/iommu_protocol.h"
typedef struct {UINT64 table,root,dte[4],audio[4];UINT8 active;} DP_IOMMU;
typedef struct {UINT32 cfg[3][64];UINT16 pm[3];} DP_PCI_STATE;
static EFI_BOOT_SERVICES *DpBs;
static EFI_FILE_PROTOCOL *DpLog;
static EFI_STATUS DpLogStatus;
static UINTN DpBytesLogged;
static UINT64 DpIommuBase;
static DP_IOMMU DpInitialTables;
static DP_PCI_STATE DpInitialPci;
static UINT64 RbLe(const UINT8 *,UINTN);
static BOOLEAN DpRead(UINT64,VOID *,UINTN);
static BOOLEAN DpQword(UINT64,UINT64 *);
static BOOLEAN DpRange(UINT64,UINT64);
static EFI_STATUS DpPreamble(EFI_SYSTEM_TABLE *,EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL **,EDKII_IOMMU_PROTOCOL **);
static EFI_STATUS DpPciState(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *,DP_PCI_STATE *);
static BOOLEAN DpPciSame(const DP_PCI_STATE *,const DP_PCI_STATE *);
