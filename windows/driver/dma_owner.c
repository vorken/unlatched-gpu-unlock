/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "dma_owner.h"
#include <string.h>

#define GU_OWNER_PAGE 4096u
#define GU_OWNER_MAX (16u * 1024u * 1024u)

void gu_owner_init(struct gu_dma_owner *o, const struct gu_owner_ops *ops,
		   void *context, struct gu_owner_slot *slots, size_t capacity)
{
	/* Initialize exactly once per PnP device, never on restart/resume. */
	memset(o, 0, sizeof(*o));
	memset(slots, 0, capacity * sizeof(*slots));
	o->ops = ops;
	o->context = context;
	o->slots = slots;
	o->capacity = capacity;
}
int gu_owner_prepare(struct gu_dma_owner *o)
{
	if (o->removed) return GU_OWNER_OFFLINE;
	if (o->prepared) return GU_OWNER_BUSY;
	o->prepared = 1;
	return GU_OWNER_OK;
}
int gu_owner_enter_d0(struct gu_dma_owner *o)
{
	if (!o->prepared || o->removed) return GU_OWNER_OFFLINE;
	if (o->online) return GU_OWNER_BUSY;
	if (o->epoch == GU_DMA_U64_MAX) return GU_OWNER_EXHAUSTED;
	++o->epoch;
	o->online = 1;
	return GU_OWNER_OK;
}
int gu_owner_leave_d0(struct gu_dma_owner *o)
{
	size_t i;
	/* Close admission before freeing the first mapping. The external lock
 * also serializes allocations/copies against power and removal callbacks. */
	o->online = 0;
	if (o->armed) return GU_OWNER_BUSY;
	for (i = 0; i < o->capacity; ++i) {
		if (o->slots[i].mapping.cookie) {
			o->ops->release(o->context, &o->slots[i].mapping);
			memset(&o->slots[i], 0, sizeof(o->slots[i]));
		}
	}
	return GU_OWNER_OK;
}
int gu_owner_release(struct gu_dma_owner *o)
{
	if (gu_owner_leave_d0(o) != GU_OWNER_OK) return GU_OWNER_BUSY;
	o->prepared = 0;
	return GU_OWNER_OK;
}
int gu_owner_remove(struct gu_dma_owner *o)
{
	o->removed = 1;
	return gu_owner_release(o);
}
int gu_owner_arm(struct gu_dma_owner *o)
{
	size_t i;
	if (!o->online || !o->prepared || o->removed) return GU_OWNER_OFFLINE;
	for (i = 0; i < o->capacity; ++i)
		if (o->slots[i].mapping.cookie) o->slots[i].published = 1;
	o->armed = 1;
	return GU_OWNER_OK;
}
void gu_owner_reset_completed(struct gu_dma_owner *o)
{
	size_t i;
	/* Only the owning PnP adapter calls this after synchronous OS reset
	 * completion. Neither timeout, pending, nor firmware success grants it. */
	o->armed = 0;
	for (i = 0; i < o->capacity; ++i) o->slots[i].published = 0;
}
static struct gu_owner_slot *gu_owner_lookup(struct gu_dma_owner *o,
					   struct gu_owner_token token)
{
	size_t i;
	if (!o->online || token.epoch != o->epoch || token.owner != o || !token.serial) return NULL;
	for (i = 0; i < o->capacity; ++i)
		if (o->slots[i].mapping.cookie && o->slots[i].serial == token.serial)
			return &o->slots[i];
	return NULL;
}
int gu_owner_allocate(struct gu_dma_owner *o, gu_dma_u64 requested,
		      struct gu_owner_token *token, gu_dma_u64 *logical)
{
	struct gu_owner_mapping m;
	struct gu_owner_slot *slot;
	gu_dma_u32 length;
	size_t i;
	if (!token || !logical) return GU_OWNER_INVALID;
	memset(token, 0, sizeof(*token));
	*logical = 0;
	if (!o->online || !o->prepared || o->removed) return GU_OWNER_OFFLINE;
	if (!requested || requested > GU_OWNER_MAX) return GU_OWNER_INVALID;
	if (o->serial == GU_DMA_U64_MAX) return GU_OWNER_EXHAUSTED;
	for (i = 0; i < o->capacity && o->slots[i].mapping.cookie; ++i) { }
	if (i == o->capacity) return GU_OWNER_NOMEM;
	slot = &o->slots[i];
	length = (gu_dma_u32)((requested + GU_OWNER_PAGE - 1) & ~(gu_dma_u64)(GU_OWNER_PAGE - 1));
	memset(&m, 0, sizeof(m));
	if (!o->ops->allocate(o->context, length, &m)) return GU_OWNER_NOMEM;
	if (!m.cookie || !m.cpu || m.length != length ||
	    m.logical < GU_OWNER_PAGE || (m.logical & (GU_OWNER_PAGE - 1)) ||
	    m.logical > 0x100000000ULL - length) {
		if (m.cookie) o->ops->release(o->context, &m);
		return GU_OWNER_ADDRESS;
	}
	memset(m.cpu, 0, length);
	slot->mapping = m;
	slot->requested = (gu_dma_u32)requested;
	slot->serial = ++o->serial;
	token->owner = o;
	token->epoch = o->epoch;
	token->serial = slot->serial;
	*logical = m.logical;
	return GU_OWNER_OK;
}
/* The in-kernel provider writes DMA buffers through the CPU address itself.
 * Describe a live token without exposing the slot table to it. */
int gu_owner_describe(struct gu_dma_owner *o, struct gu_owner_token token,
		      struct gu_owner_mapping *out)
{
	struct gu_owner_slot *slot = gu_owner_lookup(o, token);
	if (!slot) return GU_OWNER_STALE;
	*out = slot->mapping;
	return GU_OWNER_OK;
}
int gu_owner_free(struct gu_dma_owner *o, struct gu_owner_token token)
{
	struct gu_owner_slot *slot = gu_owner_lookup(o, token);
	if (!slot) return GU_OWNER_STALE;
	if (slot->published) return GU_OWNER_BUSY;
	o->ops->release(o->context, &slot->mapping);
	memset(slot, 0, sizeof(*slot));
	return GU_OWNER_OK;
}
int gu_owner_copy(struct gu_dma_owner *o, struct gu_owner_token token,
		  gu_dma_u32 offset, void *buffer, gu_dma_u32 length, int write)
{
	struct gu_owner_slot *slot = gu_owner_lookup(o, token);
	if (!slot) return GU_OWNER_STALE;
	if (slot->published) return GU_OWNER_BUSY;
	if ((!buffer && length) || offset > slot->requested ||
	    length > slot->requested - offset) return GU_OWNER_INVALID;
	if (length) {
		if (write) memcpy((unsigned char *)slot->mapping.cpu + offset, buffer, length);
		else memcpy(buffer, (unsigned char *)slot->mapping.cpu + offset, length);
	}
	return GU_OWNER_OK;
}
