/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "fake_os.h"
#include "../../driver/pnp_txn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>

struct gu_os_bar0 { void *virtual; size_t length; };
/* Provided by the test: the built-in assets, or a stub when unused. */
int gu_asset_lookup(const char *name, const u8 **data, size_t *size);

/* fake_bus_available is defined by fake_wdf.c, where the interface lives. */
int fake_assets_available = 1, fake_bar0_available = 1;
unsigned long fake_config_reads, fake_bar0_maps, fake_bar0_unmaps;
unsigned long fake_os_allocs, fake_asset_loads, fake_dbg_lines;
uint64_t fake_clock_us, fake_clock_jump_us, fake_delay_total;
unsigned fake_boot_id=1;
unsigned long fake_delay_calls;
int fake_config_short_at = -1;
int fake_config_long_fail;
uint64_t fake_now_filetime;
#ifdef GU_MSE_ONLY
void (*fake_before_config_read)(u32 Offset);
#endif
PHYSICAL_ADDRESS fake_bar0_physical;
void *fake_bar0_virtual;
u32 (*fake_reg_read)(const volatile void *);
void (*fake_reg_write)(u32, volatile void *);
void (*fake_on_delay)(void);
int fake_dbg_capture;
const char *fake_case;
char fake_dbglog[1 << 16];

u32 GuOsLeafConfigRead(struct gu_os_bus *Bus, u32 Offset, void *Buffer, u32 Length)
{
	assert(Bus && fake_interface_refs > 0);
	++fake_config_reads;
#ifdef GU_MSE_ONLY
	if (fake_before_config_read) fake_before_config_read(Offset);
#endif
	if ((int)Offset == fake_config_short_at) return 0;
	/* A 4 KiB image the bus will not answer (device gone, or a span it cannot read). */
	if (fake_config_long_fail && Length == 0x1000) return 0;
	/* The bus answers with what it has, as the standard bus interface does. */
	if (Length > fake_config_space - Offset) Length = fake_config_space - Offset;
	memcpy(Buffer, fake_config + Offset, Length);
	return Length;
}
NTSTATUS GuOsLeafBar0Map(PHYSICAL_ADDRESS Physical, size_t Length,
			 struct gu_os_bar0 **Bar0, void **Virtual)
{
	struct gu_os_bar0 *bar0;
	/* The shared code must have picked BAR0 by its bus address. */
	assert(Physical.QuadPart == fake_bar0_physical.QuadPart && fake_bar0_virtual);
	if (!fake_bar0_available) return STATUS_INSUFFICIENT_RESOURCES;
	bar0 = calloc(1, sizeof(*bar0)); assert(bar0);
	bar0->virtual = fake_bar0_virtual;
	bar0->length = Length;
	*Bar0 = bar0;
	*Virtual = bar0->virtual;
	++fake_bar0_maps;
	return STATUS_SUCCESS;
}
void GuOsLeafBar0Unmap(struct gu_os_bar0 *Bar0)
{
	++fake_bar0_unmaps;
	free(Bar0);
}
u32 GuOsRegRead(const volatile void *Virtual)
{
	assert(fake_reg_read);
	return fake_reg_read(Virtual);
}
void GuOsRegWrite(u32 Value, volatile void *Virtual)
{
#if defined(GU_OBSERVER_ONLY) || defined(GU_READINESS_ONLY)
	assert(!"observer must never write MMIO");
#endif
	assert(fake_reg_write);
	fake_reg_write(Value, Virtual);
}
u64 GuOsClockUs(void)
{
	return fake_clock_us;
}
u64 fake_boot_estimate_offset;
void GuOsTimeIdentity(u64 *SystemTime, u64 *BootTime)
{
	*BootTime = 134000000000000000ull + (u64)fake_boot_id * 1000000000ull + fake_boot_estimate_offset;
	*SystemTime = fake_now_filetime ? fake_now_filetime : *BootTime + 10000000ull;
}
/* The token's marker file. Memory stands in for the file on the disk: what a
 * case leaves here is what the next load of the same process finds. */
char fake_marker[GU_MARKER_BYTES];
int fake_marker_present, fake_marker_corrupt;
unsigned long fake_marker_bytes=GU_MARKER_BYTES;
unsigned long fake_marker_writes, fake_marker_reads;
NTSTATUS fake_marker_write_status = STATUS_SUCCESS, fake_marker_read_status = STATUS_SUCCESS;
NTSTATUS GuOsLeafMarkerWrite(const char *Text)
{
	unsigned i;
	char prepared[GU_MARKER_BYTES];
	/* Production emits all 64 bytes: padding must never expose stack data. */
	for (i = GU_ATTEMPT_TEXT; i < GU_MARKER_BYTES; i++) assert(Text[i] == 0);
	++fake_marker_writes;
	if (fake_marker_write_status != STATUS_SUCCESS) return fake_marker_write_status;
	if (!fake_marker_present) return STATUS_OBJECT_NAME_NOT_FOUND;
	if (fake_marker_bytes != GU_MARKER_BYTES) return STATUS_DATA_ERROR;
	memcpy(prepared,Text,GU_MARKER_BYTES); memcpy(prepared+10,"prepared",8);
	if (memcmp(fake_marker,prepared,GU_MARKER_BYTES)) return STATUS_DATA_ERROR;
	memcpy(fake_marker, Text, GU_MARKER_BYTES);
	fake_marker_present = 1;
	return STATUS_SUCCESS;
}
NTSTATUS GuOsLeafMarkerRead(char *Text)
{
	++fake_marker_reads;
	if (!fake_marker_present) return STATUS_OBJECT_NAME_NOT_FOUND;
	if (fake_marker_read_status != STATUS_SUCCESS) return fake_marker_read_status;
	if (fake_marker_bytes != GU_MARKER_BYTES) return STATUS_DATA_ERROR;
	memcpy(Text, fake_marker, GU_MARKER_BYTES);
	/* A disk that returns something else than what was written. */
	if (fake_marker_corrupt) Text[GU_ATTEMPT_TEXT - 1] ^= 1;
	return STATUS_SUCCESS;
}
void GuOsDelayUs(u32 Microseconds)
{
	/* A test can make every sleep overshoot to model a starved thread. */
	fake_clock_us += Microseconds + fake_clock_jump_us;
	fake_delay_total += Microseconds;
	++fake_delay_calls;
	if (fake_on_delay)
		fake_on_delay();
}
int fake_os_alloc_fail_after = -1;
#ifdef GU_UNLOCK_TESTS
union fake_live_allocation {
	struct { union fake_live_allocation *next, *previous; size_t bytes; } value;
	max_align_t alignment;
};
static union fake_live_allocation *fake_live_head;
int FakeOsRangeLive(const void *memory,size_t bytes)
{
	union fake_live_allocation *at;
	for(at=fake_live_head;at;at=at->value.next) {
		uintptr_t start=(uintptr_t)(at+1), address=(uintptr_t)memory;
		if(address>=start && bytes<=at->value.bytes && address-start<=at->value.bytes-bytes) return 1;
	}
	return 0;
}
#endif
void *GuOsAlloc(size_t Bytes)
{
	void *memory;
	if (!Bytes) return NULL;
	if (fake_os_alloc_fail_after == 0) return NULL;
	if (fake_os_alloc_fail_after > 0) fake_os_alloc_fail_after--;
#ifdef GU_UNLOCK_TESTS
	{
		union fake_live_allocation *allocation=calloc(1,sizeof(*allocation)+Bytes); assert(allocation);
		allocation->value.bytes=Bytes; allocation->value.next=fake_live_head;
		if(fake_live_head) fake_live_head->value.previous=allocation;
		fake_live_head=allocation; memory=allocation+1;
	}
#else
	memory = calloc(1, Bytes); assert(memory);
#endif
	++fake_os_allocs;
	return memory;
}
void GuOsFree(void *Memory)
{
	if (!Memory) return;
	if (!fake_os_allocs)
		fprintf(stderr, "free without a live allocation in case: %s\n",
			fake_case ? fake_case : "?");
	assert(fake_os_allocs > 0);
	--fake_os_allocs;
#ifdef GU_UNLOCK_TESTS
	{
		union fake_live_allocation *allocation=(union fake_live_allocation *)Memory-1;
		if(allocation->value.previous) allocation->value.previous->value.next=allocation->value.next;
		else fake_live_head=allocation->value.next;
		if(allocation->value.next) allocation->value.next->value.previous=allocation->value.previous;
		free(allocation);
	}
#else
	free(Memory);
#endif
}
NTSTATUS GuOsLeafAssetLoad(ULONG Index, u8 **Data, size_t *Size)
{
#if defined(GU_OBSERVER_ONLY) || defined(GU_READINESS_ONLY)
	assert(!"observer must never read firmware");
#endif
	const u8 *bytes = NULL;
	size_t size = 0;
	++fake_asset_loads;
	*Data = NULL;
	*Size = 0;
	if (!fake_assets_available || gu_asset_lookup(GuOsAssetNames[Index], &bytes, &size))
		return STATUS_OBJECT_NAME_NOT_FOUND;
	/* The shared code releases asset buffers through GuOsFree. */
	*Data = GuOsAlloc(size ? size : 1); assert(*Data);
	memcpy(*Data, bytes, size);
	*Size = size;
	return STATUS_SUCCESS;
}
void GuOsLeafFormat(char *Buffer, size_t Bytes, const char *Normalized, va_list Args)
{
	(void)vsnprintf(Buffer, Bytes, Normalized, Args);
}
size_t GuOsTextLength(const char *Text, size_t Limit)
{
	size_t length = 0;
	while (length < Limit && Text[length])
		length++;
	return length;
}
void GuOsDbgPrint(int Error, const char *Text)
{
	size_t used;
	(void)Error;
	if (!fake_dbg_capture) return;
	used = strlen(fake_dbglog);
	if (used + strlen(Text) < sizeof(fake_dbglog)) {
		strcat(fake_dbglog, Text);
		++fake_dbg_lines;
	}
}

u64 fake_shutdown_time;
NTSTATUS fake_shutdown_status;
unsigned fake_shutdown_reads;
NTSTATUS GuOsLastShutdown(u64 *Time)
{
    ++fake_shutdown_reads; *Time=fake_shutdown_time;
    return fake_shutdown_status;
}
