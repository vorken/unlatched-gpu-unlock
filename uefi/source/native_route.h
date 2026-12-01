// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "auto_protocol.h"
EFI_STATUS UaRouteOpen(EFI_HANDLE,EFI_SYSTEM_TABLE *,UA_OPTIONS *);
BOOLEAN UaSourceAllowed(EFI_SYSTEM_TABLE *,EFI_HANDLE);
EFI_STATUS UaRouteStart(VOID);
