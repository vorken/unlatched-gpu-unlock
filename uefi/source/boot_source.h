// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "native_route.h"
static inline BOOLEAN GuBootSourceAllowed(EFI_SYSTEM_TABLE *table,EFI_HANDLE device){return UaSourceAllowed(table,device);}
