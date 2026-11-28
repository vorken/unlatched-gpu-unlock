/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_HAL_H
#define GU_PNP_HAL_H
#include "../compat.h"
#include "pnp_os.h"
#include "pnp_txn.h"

/* One start has one bounded budget. The engine bounds every poll itself;
 * this is the backstop for a path that never reaches a poll. */
#define GU_TXN_DEADLINE_US 60000000ull
/* Bound on the CPU-only blocks the engine keeps at once: its work record, the
 * radix page arrays and the ROM image. */
#define GU_HAL_ALLOCS 16
struct gu_hal_map {
	void *cpu;
	dma_addr_t logical;
	struct gu_owner_token token;
	struct gu_hal_map *next;
};
struct gu_hal {
	WDFDEVICE device;
	struct gu_os_bus *bus;
	void *bar0;
	size_t bar0_len;
	BOOLEAN bar0_mapped;
	struct gu_os_assets *assets;
	/* Device configuration as the OS left it, read at PrepareHardware. */
	u16 identity_vendor, identity_device;
	u32 bars[6];
	u32 chip_prepare;
	BOOLEAN chip_valid;
	/* The engine's own pci_save_state(), kept apart from the snapshot. */
	u32 saved_bars[6];
	/* The provider's configuration image, taken before the transaction when
	 * there is one. The engine's own pci_restore_state() observes it. */
	struct gu_pci_state *pci;
	/* One transaction, from GuHalBegin to GuHalEnd. */
	struct pci_dev pdev;
	u64 dma_mask_value;
	struct firmware firmware[GU_OS_ASSET_COUNT];
	BOOLEAN master_belief, cancelled, aborted, pending_publish, retained;
	BOOLEAN timed;
	u64 began_us, deadline_us;
	ULONG config_writes, mmio_reads, mmio_writes, range_faults, arm_failures;
	size_t log_used;
	u64 log_dropped;
	CHAR log[GU_TXN_LOG_BYTES];
	ULONG dma_allocations, dma_requests;
	BOOLEAN dma_first_valid;
	size_t dma_first_requested;
	struct gu_pnp_allocation_detail dma_first;
	/* CPU-only tracking grows with the owner's live mappings. A 128 MiB
	 * firmware image alone needs 32,768 data pages plus radix tables. Kept in
	 * allocation order: the engine frees its pages oldest-first. */
	struct gu_hal_map *maps, *maps_tail;
	/* Engine blocks still live, released by GuHalEnd if the engine kept them. */
	void *engine_allocs[GU_HAL_ALLOCS];
};
/* Read-only configuration access: 0 or a negative errno. */
int GuHalConfig16(struct gu_hal *hal, u32 Offset, u16 *Value);
int GuHalConfig32(struct gu_hal *hal, u32 Offset, u32 *Value);
void GuHalBegin(struct gu_hal *hal);
void GuHalEnd(struct gu_hal *hal);
/* BAR0 read at a byte offset; ~0u when out of range, cancelled or aborted. */
u32 GuHalRead32(struct gu_hal *hal, u32 Offset);
void GuHalLog(struct gu_hal *hal, int error, const char *format, ...);
#endif
