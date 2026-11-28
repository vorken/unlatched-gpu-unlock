/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_DMA_H
#define GU_PNP_DMA_H
#if defined(GU_RETIRED_TRANSACTION_TESTS) && (defined(GU_KERNEL_BUILD) || defined(_KERNEL_MODE))
#error Historical reset/engine tests are not a deployable kernel configuration
#endif
#include <ntddk.h>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4324) /* WDF headers intentionally align request unions. */
#endif
#include <wdf.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include "dma_owner.h"

/* Registered by pnp_driver.c on the actual lower-filter WDFDEVICE. There is
 * no control-device/PDO-name binding and no user-mode hardware interface. */
NTSTATUS GuPnpDmaInitialize(WDFDEVICE Device);
NTSTATUS GuPnpDmaValidateTarget(WDFDEVICE Device);
struct gu_pnp_init_detail { NTSTATUS Context, Lock, Memory; };
struct gu_pnp_target_detail {
	NTSTATUS IdsStatus, BusStatus, AddressStatus;
	ULONG IdsBytes, IdsMatch, BusBytes, Bus, AddressBytes, Address;
};
NTSTATUS GuPnpDmaInitializeEx(WDFDEVICE, struct gu_pnp_init_detail *);
NTSTATUS GuPnpDmaValidateTargetEx(WDFDEVICE, struct gu_pnp_target_detail *);
EVT_WDF_DEVICE_PREPARE_HARDWARE GuDmaPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE GuDmaReleaseHardware;
EVT_WDF_DEVICE_D0_EXIT GuDmaD0Exit;
EVT_WDF_DEVICE_SURPRISE_REMOVAL GuDmaSurpriseRemoval;
EVT_WDF_DMA_ENABLER_FILL GuDmaFill;
EVT_WDF_DMA_ENABLER_FLUSH GuDmaFlush;
EVT_WDF_DEVICE_QUERY_STOP GuDmaQueryStop;
EVT_WDF_DEVICE_QUERY_REMOVE GuDmaQueryRemove;

/* Kernel-only cold-start transaction hook. Called synchronously inside the
 * first DMA Fill after PrepareHardware, before the lower filter completes
 * start to NVIDIA. Never replayed on D0 resume. The firmware port must call
 * Arm BEFORE publishing any address/launch write. No async work may escape.
 *
 * COLD_ONLY delegates read-only readiness and temporary-MSE cleanup to the
 * provider and denies all mapping/Arm/reset APIs. The legacy reset policy is
 * accepted only by explicitly marked host regressions, never kernel builds.
 * Safe exits require no outstanding reset. A refused historical entry reset or a
 * completed failure skips the transaction. An accepted reset without exactly
 * one completion fail-stops, even before any launch: it must not escape into
 * NVIDIA's start or driver unload. Once armed, mappings stay frozen until a
 * successful reset completes; failure after exposure also fail-stops.
 *
 * COLD_UNLOCK is the unlock attempt: like COLD_ONLY there is no entry reset
 * and the provider's cold checks gate everything, but the owner's mapping,
 * Arm and reset APIs are open for the engine. Only GU_UNLOCK_BUILD accepts it,
 * and it requires the reset interface before start, as the legacy policy did.
 * Reset-before-free and every fail-stop above apply unchanged.
 *
 * End, when given, runs after the owner's shutdown and final frees (or after
 * a skipped transaction), still inside Fill at PASSIVE_LEVEL. */
typedef NTSTATUS (*GU_START_TRANSACTION)(WDFDEVICE, void *);
typedef void (*GU_END_TRANSACTION)(WDFDEVICE, void *);
struct gu_pnp_transaction {
	GU_START_TRANSACTION Run;
	GU_END_TRANSACTION End;
	void *Context;
	ULONG EntryPolicy;
};
#define GU_PNP_ENTRY_RESET_LEGACY 0u /* historical host regression only */
#define GU_PNP_ENTRY_COLD_ONLY 1u /* no reset, mapping or Arm permitted */
#define GU_PNP_ENTRY_COLD_UNLOCK 2u /* no entry reset; engine may map, Arm, reset */
NTSTATUS GuPnpDmaSetTransaction(WDFDEVICE, const struct gu_pnp_transaction *);
int GuPnpDmaArm(WDFDEVICE);
NTSTATUS GuPnpDmaShutdown(WDFDEVICE);

/* Supported function-level reset with a bounded completion wait. Only
 * valid while the transaction runs. STATUS_SUCCESS means the OS completed
 * the reset; nothing else is ever taken as proof that DMA stopped. */
NTSTATUS GuPnpDmaReset(WDFDEVICE);

/* Device-logical mapping with its CPU address, for in-kernel firmware only.
 * There is no CPU-physical fallback and no path to user mode. */
struct gu_pnp_mapping {
	void *cpu;
	gu_dma_u64 logical;
	gu_dma_u32 length;
};
/* One common buffer can be requested from the framework in several ways.
 * They differ in the DMA enabler (the plain defaults of the reference Windows
 * port of the engine; the device's own, packet, 32-bit, version 3; and a
 * scatter-gather one with the same addressing) and in whether a logical
 * address range is asked for. The engine addresses 32 bits, so only an
 * address below 4 GiB is usable. */
#define GU_DMA_REQUESTS 6
#define GU_DMA_ENABLERS 3
#define GU_DMA_UNTRIED ((NTSTATUS)0xffffffffu)
#define GU_DMA_UNUSABLE ((gu_dma_u64)~0ull)
enum gu_dma_rejection {
	GU_DMA_ACCEPTED, GU_DMA_BELOW_PAGE, GU_DMA_UNALIGNED,
	GU_DMA_ABOVE_RANGE, GU_DMA_NO_CPU_VIEW
};
/* Per-call diagnostic, copied while the owner lock is held. Attempted is
 * false when owner/policy admission refused before the WDF allocation API;
 * Status then is NOT_SUPPORTED, never an error borrowed from an earlier call.
 * Status, Minimum and Maximum describe the last request made; Tried holds
 * every request in GU_DMA_REQUESTS order: GU_DMA_UNTRIED when not made, the
 * framework's status when it was refused, STATUS_SUCCESS and the address
 * when it produced a buffer the engine cannot address. Selected is the
 * request that produced the buffer, GU_DMA_REQUESTS when none did. First is
 * set for the device's first allocation of this start. This is internal
 * bookkeeping, not a persistent record ABI or permission. */
struct gu_pnp_allocation_detail {
	BOOLEAN Attempted;
	NTSTATUS Status;
	gu_dma_u32 Length, Alignment;
	gu_dma_u64 Minimum, Maximum;
	unsigned char Request, Tries, Selected, First, Unusable;
	NTSTATUS EnablerStatus[GU_DMA_ENABLERS];
	unsigned char Order[GU_DMA_REQUESTS]; /* actual chronological request IDs */
	struct { NTSTATUS Status; gu_dma_u64 Logical; BOOLEAN Attempted; unsigned char Rejection; } Tried[GU_DMA_REQUESTS];
};
const char *GuPnpDmaRequestName(unsigned char Request);
int GuPnpDmaMap(WDFDEVICE, gu_dma_u64, struct gu_owner_token *, struct gu_pnp_mapping *);
int GuPnpDmaMapEx(WDFDEVICE, gu_dma_u64, struct gu_owner_token *, struct gu_pnp_mapping *,
		 struct gu_pnp_allocation_detail *);
int GuPnpDmaAllocate(WDFDEVICE, gu_dma_u64, struct gu_owner_token *, gu_dma_u64 *);
int GuPnpDmaCopy(WDFDEVICE, struct gu_owner_token, gu_dma_u32, void *, gu_dma_u32, int);
int GuPnpDmaFree(WDFDEVICE, struct gu_owner_token);

/* Nonzero after a surprise removal during the running transaction: stop
 * touching the device and return. */
int GuPnpDmaCancelled(WDFDEVICE);

/* Outcome of the last start, kept in the device context. */
enum gu_pnp_entry {
	GU_PNP_ENTRY_NOT_RUN = 0,
	GU_PNP_ENTRY_OK,		/* reset completed before the provider ran */
	GU_PNP_ENTRY_SKIPPED,		/* reset failed; provider not run */
	GU_PNP_ENTRY_COLD_PROVIDER /* provider validates cold state; no reset */
};
struct gu_pnp_status {
	ULONG resets, reset_failures;	/* completed / failed reset requests */
	NTSTATUS entry_reset;		/* cold: NOT_SUPPORTED, not attempted */
	ULONG entry;			/* enum gu_pnp_entry */
	BOOLEAN exposed;			/* a launch was armed in this start */
	BOOLEAN cancelled;		/* surprise removal mid-transaction */
};
void GuPnpDmaGetStatus(WDFDEVICE, struct gu_pnp_status *);
#endif
