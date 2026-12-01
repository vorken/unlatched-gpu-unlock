// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "auto_protocol.h"
EFI_STATUS UaOpen(EFI_SYSTEM_TABLE *,const UA_OPTIONS *);
EFI_STATUS UaConsume(VOID);
EFI_STATUS UaComplete(BOOLEAN,INT32,UINT32,UINT32,BOOLEAN,UINTN,const UINT8 *);
EFI_STATUS UaHandoff(VOID);
EFI_STATUS UaDisarm(VOID);
VOID UaReturned(EFI_STATUS);
const UA_BANK *UaCurrent(VOID);
BOOLEAN UaEligible(VOID);
BOOLEAN UaWasSpent(VOID);
BOOLEAN UaGuardUnsafe(VOID);
const CHAR16 *UaRunName(VOID);
