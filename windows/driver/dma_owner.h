/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_DMA_OWNER_H
#define GU_DMA_OWNER_H
#ifdef _KERNEL_MODE
#include <ntddk.h>
typedef UINT64 gu_dma_u64;
typedef UINT32 gu_dma_u32;
#else
#include <stddef.h>
#include <stdint.h>
typedef uint64_t gu_dma_u64;
typedef uint32_t gu_dma_u32;
#endif
#define GU_DMA_U64_MAX (~(gu_dma_u64)0)

/* All entry points require the owner's PASSIVE_LEVEL lock. Arming freezes
 * mappings until a completed device reset, not a firmware return value. */
enum gu_owner_result {
	GU_OWNER_OK, GU_OWNER_OFFLINE, GU_OWNER_INVALID, GU_OWNER_NOMEM,
	GU_OWNER_STALE, GU_OWNER_BUSY, GU_OWNER_ADDRESS, GU_OWNER_EXHAUSTED
};
struct gu_owner_mapping {
	void *cookie;
	void *cpu;
	gu_dma_u64 logical;
	gu_dma_u32 length;
};
struct gu_owner_ops {
	int (*allocate)(void *, gu_dma_u32, struct gu_owner_mapping *);
	void (*release)(void *, struct gu_owner_mapping *);
};
struct gu_dma_owner;
/* Internal token, not a user/kernel wire ABI. The owner guard prevents a
 * token from one device being accepted by another device at the same epoch. */
struct gu_owner_token { gu_dma_u64 epoch, serial; const struct gu_dma_owner *owner; };
struct gu_owner_slot {
	struct gu_owner_mapping mapping;
	gu_dma_u64 serial;
	gu_dma_u32 requested;
	int published;
};
struct gu_dma_owner {
	const struct gu_owner_ops *ops;
	void *context;
	struct gu_owner_slot *slots;
	size_t capacity;
	gu_dma_u64 epoch, serial;
	int prepared, online, removed, armed;
};
void gu_owner_init(struct gu_dma_owner *, const struct gu_owner_ops *, void *,
		   struct gu_owner_slot *, size_t);
int gu_owner_prepare(struct gu_dma_owner *);
int gu_owner_enter_d0(struct gu_dma_owner *);
int gu_owner_leave_d0(struct gu_dma_owner *);
int gu_owner_release(struct gu_dma_owner *);
int gu_owner_remove(struct gu_dma_owner *);
int gu_owner_arm(struct gu_dma_owner *);
void gu_owner_reset_completed(struct gu_dma_owner *);
int gu_owner_allocate(struct gu_dma_owner *, gu_dma_u64, struct gu_owner_token *, gu_dma_u64 *);
int gu_owner_free(struct gu_dma_owner *, struct gu_owner_token);
int gu_owner_describe(struct gu_dma_owner *, struct gu_owner_token, struct gu_owner_mapping *);
int gu_owner_copy(struct gu_dma_owner *, struct gu_owner_token, gu_dma_u32, void *, gu_dma_u32, int);
#endif
