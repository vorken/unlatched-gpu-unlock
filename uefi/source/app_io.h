// Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "port.h"
#include <Protocol/SimpleFileSystem.h>
EFI_FILE_PROTOCOL *GuIoFile(VOID);
VOID GuIoSetQuiet(BOOLEAN quiet);
EFI_STATUS GuIoOpen(EFI_HANDLE Image, EFI_SYSTEM_TABLE *Table);
EFI_STATUS GuIoOpenRun(EFI_HANDLE Image, EFI_SYSTEM_TABLE *Table, UINTN Slot);
EFI_STATUS GuIoClose(VOID);
EFI_STATUS GuIoSeal(VOID);
BOOLEAN GuIoVerified(VOID);
VOID GuIoDescribe(VOID);
#define GU_LOG_CAPACITY (1024U * 1024U)
#ifdef GU_LOG_ONLY_BUILD
#define GU_LOG_DIRECTORY L"\\GA104-UR3-LOGCHECK"
#define GU_LOG_FILENAME L"LOGCHECK.TXT"
#else
#define GU_LOG_DIRECTORY L"\\EFI\\GA104\\UR4"
#define GU_LOG_FILENAME L"UNLOCK.TXT"
#endif
typedef struct {
  EFI_STATUS pre_release,before_close,reopened,close;
  UINTN bytes,first_bad;
  UINT8 digest[32];
  BOOLEAN sealed,confirmed;
} GU_IO_PROOF;
VOID GuIoGetProof(GU_IO_PROOF *proof);
EFI_STATUS GuLoadAssets(VOID);
VOID GuReleaseAssets(VOID);
BOOLEAN GuLogReady(VOID);
VOID GuConsole(const char *Text);
