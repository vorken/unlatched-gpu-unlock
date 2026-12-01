/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <Uefi.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/PciIo.h>
#define GU_ARENA_BYTES (96U << 20)
#define GU_BANK_BYTES (511U * 4096U)
#define GU_BANK_COUNT ((GU_ARENA_BYTES+GU_BANK_BYTES-1)/GU_BANK_BYTES)
#define GU_TABLE_LIMIT 128U
EFI_STATUS GuRootDiscover(EFI_HANDLE, EFI_SYSTEM_TABLE *, EFI_FILE_PROTOCOL *);
EFI_STATUS GuRootPrepare(VOID);
EFI_STATUS GuRootFinish(VOID);
BOOLEAN GuRootDisplay(VOID);
BOOLEAN GuRootClean(VOID);
EFI_PCI_IO_PROTOCOL *GuRootView(VOID);
EFI_STATUS GuArenaAllocate(UINTN, VOID **, UINT64 *);
EFI_STATUS GuArenaFree(VOID *, UINT64);
EFI_STATUS GuArenaFreeExact(VOID *, UINT64, UINTN);
BOOLEAN GuRootContainment(VOID);
