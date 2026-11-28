/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "../../driver/dma_owner.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fake { struct gu_dma_owner *owner; unsigned live, allocated, released; uint64_t logical; };
static int allocate(void *v,uint32_t n,struct gu_owner_mapping *m) {
	struct fake *f=v; m->cpu=malloc(n); assert(m->cpu);
	m->cookie=m->cpu; m->logical=f->logical; m->length=n;
	++f->live; ++f->allocated; return 1;
}
static void release(void *v,struct gu_owner_mapping *m) {
	struct fake *f=v; assert(f->live); --f->live; ++f->released;
	free(m->cookie);
}
static const struct gu_owner_ops ops={allocate,release};
int main(void) {
	struct gu_dma_owner owner;
	struct gu_owner_slot slots[4];
	struct fake f={&owner,0,0,0,0x12000000};
	struct gu_owner_token tokens[4], invalid;
	uint64_t logical;
	unsigned i;
	gu_owner_init(&owner,&ops,&f,slots,4);
	assert(gu_owner_prepare(&owner)==0);
	assert(gu_owner_enter_d0(&owner)==0);
	assert(gu_owner_enter_d0(&owner)==GU_OWNER_BUSY);
	assert(gu_owner_allocate(&owner,0,&invalid,&logical)==GU_OWNER_INVALID);
	assert(gu_owner_allocate(&owner,UINT64_MAX,&invalid,&logical)==GU_OWNER_INVALID);
	f.logical=0xfffff000ULL;
	assert(gu_owner_allocate(&owner,4096,&tokens[0],&logical)==0);
	assert(gu_owner_free(&owner,tokens[0])==0);
	assert(gu_owner_free(&owner,tokens[0])==GU_OWNER_STALE);
	f.logical=0x100000000ULL;
	assert(gu_owner_allocate(&owner,4096,&invalid,&logical)==GU_OWNER_ADDRESS && !f.live);
	f.logical=0x12000000;
	/* Repeated resume and resource-rebalance cycles, including partial starts. */
	for(i=0;i<1000;++i) {
		unsigned j;
		for(j=0;j<4;++j) assert(gu_owner_allocate(&owner,4096+j,&tokens[j],&logical)==0);
		gu_owner_leave_d0(&owner);
		assert(!owner.online && !f.live);
		assert(gu_owner_copy(&owner,tokens[0],0,NULL,0,0)==GU_OWNER_STALE);
		if(i&1) { gu_owner_release(&owner); assert(gu_owner_prepare(&owner)==0); }
		assert(gu_owner_enter_d0(&owner)==0);
		assert(gu_owner_free(&owner,tokens[0])==GU_OWNER_STALE);
	}
	owner.serial=UINT64_MAX;
	assert(gu_owner_allocate(&owner,4096,&invalid,&logical)==GU_OWNER_EXHAUSTED);
	gu_owner_leave_d0(&owner); owner.epoch=UINT64_MAX;
	assert(gu_owner_enter_d0(&owner)==GU_OWNER_EXHAUSTED && !owner.online);
	gu_owner_remove(&owner);
	assert(gu_owner_prepare(&owner)==GU_OWNER_OFFLINE);
	assert(f.allocated==f.released && !f.live);
	puts("PASS: production owner core, 1000 power/rebalance cycles, last 32-bit page, bounds, double free, generation overflow");
	return 0;
}
