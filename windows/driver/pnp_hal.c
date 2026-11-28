/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * In-kernel HAL for the Linux-kernel API in compat.h. The unmodified engine
 * (unlock_610.c and its helpers) runs against this file instead of hal.c.
 *
 * Every DMA buffer is a device-logical mapping from the PnP owner. The first
 * write barrier after a buffer exists arms the owner, so each address or
 * launch write is preceded by a completed arm. Nothing else maps memory.
 *
 * Configuration space is read-only to the engine. The OS owns BARs and bus
 * mastering, so the engine's command-register writes only change the view it
 * is shown, and its reset request becomes the owning stack's supported
 * function-level reset. Nothing is written to the configuration space here:
 * around that reset the engine's own pci_restore_state() only observes (mode 4).
 */
#include "pnp_hal.h"
#include "pnp_pci_state.h"

#define GU_HAL_MAP_MAX (16u * 1024u * 1024u)
#define GU_HAL_DELAY_MAX 50000u

static struct gu_hal *gu_hal_current;

static int GuHalConfig8(struct gu_hal *hal, u32 offset, u8 *value);
int GuHalConfig16(struct gu_hal *hal, u32 offset, u16 *value);
int GuHalConfig32(struct gu_hal *hal, u32 offset, u32 *value);
static int GuHalFindCap(struct gu_hal *hal, u8 id, u8 *position);
static int GuHalStopped(struct gu_hal *hal);
static void GuHalDmaReport(struct gu_hal *, const struct gu_pnp_allocation_detail *, size_t);

/* Engine bookkeeping, tracked for one transaction. The engine keeps its own
 * state when it cannot prove firmware stopped; here the owner's completed
 * reset is that proof, so GuHalEnd releases whatever is still outstanding. */
static int GuHalTrack(struct gu_hal *hal, void *memory)
{
	unsigned int i;
	if (!memory)
		return 1;
	if (!hal)
		return 0;
	for (i = 0; i < GU_HAL_ALLOCS; i++)
		if (!hal->engine_allocs[i]) {
			hal->engine_allocs[i] = memory;
			return 1;
		}
	return 0;
}
void *win_kvcalloc(size_t count, size_t size, int flags)
{
	struct gu_hal *hal = gu_hal_current;
	void *memory;
	(void)flags;
	if (!count || !size || count > (size_t)-1 / size)
		return NULL;
	memory = GuOsAlloc(count * size);
	if (memory && !GuHalTrack(hal, memory)) {
		GuOsFree(memory);
		return NULL;
	}
	return memory;
}
void *win_kzalloc(size_t size, int flags)
{
	return win_kvcalloc(1, size, flags);
}
void *win_kvmalloc(size_t size, int flags)
{
	return win_kvcalloc(1, size, flags);
}
void win_kfree(void *memory)
{
	struct gu_hal *hal = gu_hal_current;
	unsigned int i;
	if (!memory)
		return;
	if (hal)
		for (i = 0; i < GU_HAL_ALLOCS; i++)
			if (hal->engine_allocs[i] == memory) {
				hal->engine_allocs[i] = NULL;
				break;
			}
	GuOsFree(memory);
}

/* ------------------------------------------------------------- logging */

static void GuHalLogV(struct gu_hal *hal, int error, const char *format, va_list args)
{
	char text[512];
	size_t used, keep;
	if (!format)
		return;
	used = GuOsFormat(text, sizeof(text), format, args);
	GuOsDbgPrint(error, text);
	if (!hal || !used)
		return;
	/* Keep the newest messages: drop the oldest half when the record is full. */
	if (hal->log_used + used + 1 > sizeof(hal->log)) {
		keep = sizeof(hal->log) / 2;
		hal->log_dropped += hal->log_used - keep;
		RtlMoveMemory(hal->log, hal->log + hal->log_used - keep, keep);
		hal->log_used = keep;
	}
	RtlCopyMemory(hal->log + hal->log_used, text, used);
	hal->log_used += used;
	hal->log[hal->log_used] = 0;
}
void GuHalLog(struct gu_hal *hal, int error, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	GuHalLogV(hal, error, format, args);
	va_end(args);
}
void win_log(int error, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	GuHalLogV(gu_hal_current, error, format, args);
	va_end(args);
}
void win_dev_log(struct device *dev, int error, const char *format, ...)
{
	/* struct device is the first member of struct pci_dev. */
	const struct pci_dev *pdev = (const struct pci_dev *)dev;
	va_list args;
	va_start(args, format);
	GuHalLogV(pdev ? (struct gu_hal *)pdev->wdev : gu_hal_current, error, format, args);
	va_end(args);
}

/* ---------------------------------------------------------- lifecycle */

void GuHalBegin(struct gu_hal *hal)
{
	static const char name[] = "0000:01:00.0";
	u8 position = 0;
	u16 command = 0;
	hal->cancelled = FALSE;
	hal->aborted = FALSE;
	hal->pending_publish = FALSE;
	hal->retained = FALSE;
	hal->config_writes = 0;
	hal->mmio_reads = 0;
	hal->mmio_writes = 0;
	hal->range_faults = 0;
	hal->arm_failures = 0;
	hal->dma_allocations = hal->dma_requests = 0;
	hal->dma_first_valid = FALSE;
	/* Only drops during this transaction can lose its first allocation. */
	hal->log_dropped = 0;
	RtlZeroMemory(hal->engine_allocs, sizeof(hal->engine_allocs));
	/* The log ring keeps the prepare messages; oldest lines drop first. */
	hal->maps = NULL;
	hal->maps_tail = NULL;
	hal->timed = TRUE;
	hal->began_us = GuOsClockUs();
	hal->deadline_us = GU_TXN_DEADLINE_US;
	RtlZeroMemory(&hal->pdev, sizeof(hal->pdev));
	hal->pdev.vendor = hal->identity_vendor;
	hal->pdev.device = hal->identity_device;
	hal->pdev.current_state = PCI_D0;
	hal->pdev.refs = 1;
	hal->pdev.bar_len = hal->bar0_len;
	hal->pdev.wdev = hal;
	RtlCopyMemory(hal->pdev.name, name, sizeof(name));
	hal->dma_mask_value = 0xffffffffull;
	hal->pdev.dev.dma_mask = &hal->dma_mask_value;
	hal->pdev.dev.coherent_dma_mask = 0xffffffffull;
	/* Only the engine reads the command register through the view below. It
	 * opens reflecting what the device really answers. */
	hal->master_belief = FALSE;
	if (!GuHalConfig16(hal, PCI_COMMAND, &command))
		hal->master_belief = (command & PCI_COMMAND_MASTER) != 0;
	hal->pdev.pm_cap = 0;
	/* Like Linux's struct pci_dev.pm_cap this is the capability's offset:
	 * the engine reads the PMCSR at pm_cap + PCI_PM_CTRL itself. */
	if (!GuHalFindCap(hal, 0x01, &position))	/* PCI_CAP_ID_PM */
		hal->pdev.pm_cap = position;
	gu_hal_current = hal;
}
void GuHalEnd(struct gu_hal *hal)
{
	unsigned i;
	ULONG left = 0;
	struct gu_hal_map *mapping;
	if (gu_hal_current == hal)
		gu_hal_current = NULL;
	while ((mapping = hal->maps) != NULL) {
		hal->maps = mapping->next;
		GuOsFree(mapping);
		left++;
	}
	hal->maps_tail = NULL;
	/* The owner releases any buffer the engine could not free itself, but
	 * only after a completed reset. */
	if (left)
		GuHalLog(hal, 0, "owner still holds %lu firmware buffers\n", (unsigned long)left);
	/* Bookkeeping the engine retained is CPU-only memory: nothing refers to
	 * it once the engine has returned. */
	left = 0;
	for (i = 0; i < GU_HAL_ALLOCS; i++)
		if (hal->engine_allocs[i]) {
			GuOsFree(hal->engine_allocs[i]);
			hal->engine_allocs[i] = NULL;
			left++;
		}
	if (left)
		GuHalLog(hal, 0, "released %lu engine allocations a failed transaction retained\n",
			 (unsigned long)left);
	/* All request lines are emitted as they happen; persistence is a bounded
	 * tail. Repeat the first allocation's evidence after a long run rather
	 * than presenting the surviving lines as the complete request history. */
	if (hal->log_dropped && hal->dma_first_valid && hal->dma_allocations > 1) {
		GuHalLog(hal, 0, "common buffer trace: first allocation replay (sample, not new requests)\n");
		GuHalDmaReport(hal, &hal->dma_first, hal->dma_first_requested);
	}
	GuHalLog(hal, 0, "common buffer trace: allocations=%u requests=%u scope=bounded_tail; "
		 "earlier lines may be absent\n", (unsigned)hal->dma_allocations, (unsigned)hal->dma_requests);
}
u32 GuHalRead32(struct gu_hal *hal, u32 offset)
{
	if (GuHalStopped(hal) || !hal->bar0_mapped ||
	    offset > hal->bar0_len || hal->bar0_len - offset < 4)
		return ~0u;
	hal->mmio_reads++;
	return GuOsRegRead((volatile void *)((uintptr_t)hal->bar0 + offset));
}

/* --------------------------------------------------------------- time */

ktime_t ktime_get(void)
{
	return (ktime_t)GuOsClockUs();
}
static int GuHalStopped(struct gu_hal *hal)
{
	if (!hal)
		return 1;
	/* Observed at every device access: the owner's flag can be raised by
	 * a surprise removal while the engine is between two polls. */
	if (!hal->cancelled && GuPnpDmaCancelled(hal->device)) {
		hal->cancelled = TRUE;
		GuHalLog(hal, 1, "device removed during the transaction\n");
	}
	if (hal->timed && !hal->aborted &&
	    GuOsClockUs() - hal->began_us > hal->deadline_us) {
		hal->aborted = TRUE;
		GuHalLog(hal, 1, "transaction budget of %llu us exhausted\n",
			 (unsigned long long)hal->deadline_us);
	}
	return hal->cancelled || hal->aborted;
}
void usleep_range(unsigned long min, unsigned long max)
{
	struct gu_hal *hal = gu_hal_current;
	(void)min;
	if (!max || GuHalStopped(hal))
		return;
	GuOsDelayUs((u32)(max > GU_HAL_DELAY_MAX ? GU_HAL_DELAY_MAX : max));
}
void msleep(unsigned int msecs)
{
	while (msecs) {
		unsigned int chunk = msecs > 50 ? 50 : msecs;
		usleep_range(chunk * 1000u, chunk * 1000u);
		msecs -= chunk;
	}
}

/* ---------------------------------------------------------------- pci */

struct pci_dev *pci_dev_get(struct pci_dev *pdev)
{
	if (pdev)
		pdev->refs++;
	return pdev;
}
void pci_dev_put(struct pci_dev *pdev)
{
	if (pdev && pdev->refs > 0)
		pdev->refs--;
}
void pci_dev_lock(struct pci_dev *pdev) { UNREFERENCED_PARAMETER(pdev); }
void pci_dev_unlock(struct pci_dev *pdev) { UNREFERENCED_PARAMETER(pdev); }

static int GuHalConfig(struct gu_hal *hal, u32 offset, void *buffer, u32 length)
{
	if (!hal->bus || offset > 0x100u || length > 0x100u - offset)
		return -EIO;
	return GuOsConfigRead(hal->bus, offset, buffer, length) == length ? 0 : -EIO;
}
static int GuHalConfig8(struct gu_hal *hal, u32 offset, u8 *value)
{
	*value = 0xff;
	return GuHalConfig(hal, offset, value, sizeof(*value));
}
int GuHalConfig16(struct gu_hal *hal, u32 offset, u16 *value)
{
	*value = 0xffff;
	return GuHalConfig(hal, offset, value, sizeof(*value));
}
int GuHalConfig32(struct gu_hal *hal, u32 offset, u32 *value)
{
	*value = ~0u;
	return GuHalConfig(hal, offset, value, sizeof(*value));
}
static int GuHalFindCap(struct gu_hal *hal, u8 id, u8 *position)
{
	u8 next = 0, found = 0;
	unsigned int i;
	if (GuHalConfig8(hal, 0x34, &next))	/* PCI_CAPABILITY_LIST */
		return -EIO;
	for (i = 0; i < 48 && next >= 0x40 && !(next & 3); i++) {
		u8 at = next;
		if (GuHalConfig8(hal, at, &found))
			return -EIO;
		if (found == id) {
			*position = at;
			return 0;
		}
		if (GuHalConfig8(hal, at + 1, &next))
			return -EIO;
	}
	return -ENOENT;
}
/* The engine toggles bus mastering around its reset. The OS owns that bit on
 * this stack, so the device keeps it; the engine sees its own intent. */
static u16 GuHalCommandView(struct gu_hal *hal, u16 real)
{
	return hal->master_belief ? (u16)(real | PCI_COMMAND_MASTER) :
				    (u16)(real & (u16)~PCI_COMMAND_MASTER);
}
int pci_read_config_word(struct pci_dev *pdev, int where, u16 *value)
{
	struct gu_hal *hal = pdev->wdev;
	int ret = GuHalConfig16(hal, (u32)where, value);
	if (!ret && where == PCI_COMMAND)
		*value = GuHalCommandView(hal, *value);
	return ret;
}
int pci_read_config_dword(struct pci_dev *pdev, int where, u32 *value)
{
	return GuHalConfig32(pdev->wdev, (u32)where, value);
}
int pci_write_config_word(struct pci_dev *pdev, int where, u16 value)
{
	struct gu_hal *hal = pdev->wdev;
	hal->config_writes++;
	if (where != PCI_COMMAND) {
		GuHalLog(hal, 1, "refused configuration write at %#x\n", (unsigned)where);
		return -EOPNOTSUPP;
	}
	hal->master_belief = (value & PCI_COMMAND_MASTER) != 0;
	return 0;
}
static int GuHalPcieCap(struct gu_hal *hal, u8 *position)
{
	int ret = GuHalFindCap(hal, 0x10, position);	/* PCI_CAP_ID_EXP */
	return ret ? -EOPNOTSUPP : 0;
}
int pcie_capability_read_word(struct pci_dev *pdev, int where, u16 *value)
{
	u8 position;
	struct gu_hal *hal = pdev->wdev;
	int ret = GuHalPcieCap(hal, &position);
	if (ret)
		return ret;
	return GuHalConfig16(hal, (u32)position + (u32)where, value);
}
int pcie_capability_read_dword(struct pci_dev *pdev, int where, u32 *value)
{
	u8 position;
	struct gu_hal *hal = pdev->wdev;
	int ret = GuHalPcieCap(hal, &position);
	if (ret)
		return ret;
	return GuHalConfig32(hal, (u32)position + (u32)where, value);
}
int pci_is_pcie(struct pci_dev *pdev)
{
	u8 position;
	return GuHalPcieCap(pdev->wdev, &position) == 0;
}
int pci_select_bars(struct pci_dev *pdev, int type)
{
	struct gu_hal *hal = pdev->wdev;
	unsigned int i, mask = 0;
	UNREFERENCED_PARAMETER(type);
	for (i = 0; i < 6; i++)
		if (!(hal->bars[i] & 1))
			mask |= 1u << i;
	return (int)mask;
}
int pci_request_region(struct pci_dev *pdev, int bar, const char *name)
{
	/* BAR0 is already assigned to this very device by the OS. */
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(bar);
	UNREFERENCED_PARAMETER(name);
	return 0;
}
void pci_release_region(struct pci_dev *pdev, int bar)
{
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(bar);
}
int aperture_remove_conflicting_pci_devices(struct pci_dev *pdev, const char *name)
{
	/* Only the function driver owns display apertures here. */
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(name);
	return 0;
}
int pci_enable_device_mem(struct pci_dev *pdev)
{
	struct gu_hal *hal = pdev->wdev;
	u16 command = 0;
	/* Memory decode is the OS's to set. Without it no BAR is reachable. */
	if (GuHalConfig16(hal, PCI_COMMAND, &command) || !(command & PCI_COMMAND_MEMORY))
		return -EIO;
	return 0;
}
void pci_disable_device(struct pci_dev *pdev) { UNREFERENCED_PARAMETER(pdev); }
resource_size_t pci_resource_len(struct pci_dev *pdev, int bar)
{
	return bar == 0 ? (resource_size_t)pdev->bar_len : 0;
}
u8 *pci_iomap(struct pci_dev *pdev, int bar, unsigned long maxlen)
{
	struct gu_hal *hal = pdev->wdev;
	UNREFERENCED_PARAMETER(maxlen);
	/* Mapped by the provider for the whole start; nothing to undo here. */
	return bar == 0 && hal->bar0_mapped ? (u8 *)hal->bar0 : NULL;
}
void pci_iounmap(struct pci_dev *pdev, u8 *addr)
{
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(addr);
}
void *pci_map_rom(struct pci_dev *pdev, size_t *size)
{
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(size);
	return NULL;
}
void pci_unmap_rom(struct pci_dev *pdev, void *rom)
{
	UNREFERENCED_PARAMETER(pdev);
	UNREFERENCED_PARAMETER(rom);
}
int pci_save_state(struct pci_dev *pdev)
{
	struct gu_hal *hal = pdev->wdev;
	u32 bar;
	unsigned int i;
	for (i = 0; i < 6; i++) {
		if (GuHalConfig32(hal, PCI_BASE_ADDRESS_0 + i * 4, &bar))
			return -EIO;
		hal->saved_bars[i] = bar;
	}
	return 0;
}
void pci_restore_state(struct pci_dev *pdev)
{
	/* Nothing is written. The reset was the operating system's, and the
	 * header and the capabilities are the operating system's to modify
	 * (Microsoft, Accessing PCI device configuration space). Right after the
	 * reset the configuration space is compared with the provider's image and
	 * every difference is recorded; the engine then reads the registers back
	 * and stops on any difference that matters to it. */
	struct gu_hal *hal = pdev->wdev;
	u16 command = 0;
	u32 bar;
	unsigned int i;
	if (hal->pci) {
		(void)GuPciObserve(hal->pci);
#ifdef GU_UNLOCK_BUILD
		GuPciHandoffResetImage(hal->pci);
#endif
	}
	for (i = 0; i < 6; i++)
		if (!GuHalConfig32(hal, PCI_BASE_ADDRESS_0 + i * 4, &bar) && bar != hal->saved_bars[i])
			GuHalLog(hal, 1, "BAR%u changed across the reset: %#x was %#x\n", i,
				 (unsigned)bar, (unsigned)hal->saved_bars[i]);
	if (!GuHalConfig16(hal, PCI_COMMAND, &command))
		GuHalLog(hal, 0, "command register after the reset: %#x\n", (unsigned)command);
}
void pci_set_master(struct pci_dev *pdev)
{
	struct gu_hal *hal = pdev->wdev;
	u16 command = 0;
	/* The OS enables bus mastering for a started device. If it did not, the
	 * engine's own read-back below fails and no firmware is launched. */
	hal->master_belief = !GuHalConfig16(hal, PCI_COMMAND, &command) &&
			     (command & PCI_COMMAND_MASTER) != 0;
}
void pci_clear_master(struct pci_dev *pdev)
{
	((struct gu_hal *)pdev->wdev)->master_belief = FALSE;
}
int pcie_flr(struct pci_dev *pdev)
{
	struct gu_hal *hal = pdev->wdev;
	NTSTATUS status = GuPnpDmaReset(hal->device);
	/* The completed reset cleared the owner's publication state. Any later
	 * publication by the engine must arm again before it reaches the device. */
	hal->pending_publish = TRUE;
	if (status != STATUS_SUCCESS) {
		GuHalLog(hal, 1, "supported function-level reset failed: %#x\n", (unsigned)status);
		return -EIO;
	}
	return 0;
}

/* ---------------------------------------------------------------- dma */

/* What the requests for one buffer returned, one line per request made. */
static void GuHalDmaReport(struct gu_hal *hal, const struct gu_pnp_allocation_detail *detail, size_t requested)
{
	unsigned char i, at;
	static const char *const reasons[] = { "none", "below first page", "unaligned logical address",
		"buffer crosses the 4 GiB boundary", "missing CPU view" };
	GuHalLog(hal, 0, "common buffer requests: DMA enablers packet32=0x%08x scatter32=0x%08x "
		 "default=0x%08x, tries=%u requested=%zu bytes=%u\n",
		 (unsigned int)(ULONG)detail->EnablerStatus[0], (unsigned int)(ULONG)detail->EnablerStatus[1],
		 (unsigned int)(ULONG)detail->EnablerStatus[2], (unsigned)detail->Tries,
		 requested, (unsigned)detail->Length);
	for (at = 0; at < detail->Tries; at++) {
		i = detail->Order[at];
		if (i >= GU_DMA_REQUESTS || !detail->Tried[i].Attempted) continue;
		if (i == detail->Selected)
			GuHalLog(hal, 0, "  %s: answered 0x%016llx, used\n", GuPnpDmaRequestName(i),
				 (unsigned long long)detail->Tried[i].Logical);
		else if (detail->Tried[i].Status == STATUS_SUCCESS)
			GuHalLog(hal, 0, "  %s: answered 0x%016llx, rejected: %s\n",
				 GuPnpDmaRequestName(i), (unsigned long long)detail->Tried[i].Logical,
				 detail->Tried[i].Rejection < sizeof(reasons)/sizeof(reasons[0]) ?
				 reasons[detail->Tried[i].Rejection] : "invalid buffer");
		else
			GuHalLog(hal, 0, "  %s: refused 0x%08x\n", GuPnpDmaRequestName(i),
				 (unsigned int)(ULONG)detail->Tried[i].Status);
	}
}

void *dma_alloc_coherent(struct device *dev, size_t size, dma_addr_t *dma, int flags)
{
	struct pci_dev *pdev = (struct pci_dev *)dev;
	struct gu_hal *hal = pdev->wdev;
	struct gu_pnp_mapping mapping;
	struct gu_pnp_allocation_detail detail;
	struct gu_owner_token token;
	struct gu_hal_map *slot;
	int result;
	UNREFERENCED_PARAMETER(flags);
	if (!dma || GuHalStopped(hal) || !size || size > GU_HAL_MAP_MAX)
		return NULL;
	slot = GuOsAlloc(sizeof(*slot));
	if (!slot)
		return NULL;
	result = GuPnpDmaMapEx(hal->device, size, &token, &mapping, &detail);
	if (detail.Attempted) {
		hal->dma_allocations++;
		hal->dma_requests += detail.Tries;
		if (!hal->dma_first_valid) {
			hal->dma_first = detail;
			hal->dma_first_requested = size;
			hal->dma_first_valid = TRUE;
		}
	}
	if (result != GU_OWNER_OK) {
		GuOsFree(slot);
		GuHalLog(hal, 1, "owner mapping refused %zu bytes: %d; WDF common buffer "
			 "attempted=%u status=0x%08x bytes=%u alignment=0x%x min=0x%llx max=0x%llx\n",
			 size, result, (unsigned int)detail.Attempted, (unsigned int)(ULONG)detail.Status,
			 (unsigned int)detail.Length, (unsigned int)detail.Alignment,
			 (unsigned long long)detail.Minimum, (unsigned long long)detail.Maximum);
		GuHalDmaReport(hal, &detail, size);
		return NULL;
	}
	/* The first buffer of a start says where the device's memory went, and
	 * which request it took; later ones only when they needed more than the
	 * request that answered last time. */
	if (detail.Tries > 1 || detail.First)
		GuHalLog(hal, 0, "common buffer: %s answered 0x%016llx for %u bytes after %u request(s)\n",
			 GuPnpDmaRequestName(detail.Selected), (unsigned long long)mapping.logical,
			 (unsigned int)detail.Length, (unsigned)detail.Tries);
	GuHalDmaReport(hal, &detail, size);
	slot->cpu = mapping.cpu;
	slot->logical = mapping.logical;
	slot->token = token;
	/* Appended in allocation order. The engine frees its radix pages
	 * oldest-first, so each free finds its node at the head; inserting at the
	 * head would walk the whole remaining list for every one of them. */
	slot->next = NULL;
	if (hal->maps_tail)
		hal->maps_tail->next = slot;
	else
		hal->maps = slot;
	hal->maps_tail = slot;
	*dma = mapping.logical;
	/* The buffer exists. The next write barrier arms before anything is
	 * told where it is. */
	hal->pending_publish = TRUE;
	return mapping.cpu;
}
void dma_free_coherent(struct device *dev, size_t size, void *cpu, dma_addr_t dma)
{
	struct pci_dev *pdev = (struct pci_dev *)dev;
	struct gu_hal *hal = pdev->wdev;
	struct gu_hal_map **link = &hal->maps, *slot;
	int result;
	UNREFERENCED_PARAMETER(size);
	if (!cpu)
		return;
	while ((slot = *link) != NULL && (slot->cpu != cpu || slot->logical != dma))
		link = &slot->next;
	if (!slot) {
		GuHalLog(hal, 1, "free of an unknown buffer %#llx\n",
			 (unsigned long long)(uintptr_t)cpu);
		return;
	}
	result = GuPnpDmaFree(hal->device, slot->token);
	if (result == GU_OWNER_OK) {
		if (slot == hal->maps_tail)
			hal->maps_tail = link == &hal->maps ? NULL :
				container_of(link, struct gu_hal_map, next);
		*link = slot->next;
		GuOsFree(slot);
	}
	/* Otherwise the owner keeps it frozen until a completed device reset. */
}
int dma_set_mask(struct device *dev, u64 mask)
{
	/* Device-logical addresses never exceed 32 bits. */
	if (!dev || !dev->dma_mask || mask < 0xffffffffull)
		return -EINVAL;
	*dev->dma_mask = mask;
	return 0;
}
int dma_set_coherent_mask(struct device *dev, u64 mask)
{
	if (!dev || mask < 0xffffffffull)
		return -EINVAL;
	dev->coherent_dma_mask = mask;
	return 0;
}
void win_dma_wmb(void)
{
	struct gu_hal *hal = gu_hal_current;
	if (hal && hal->pending_publish) {
		hal->pending_publish = FALSE;
		if (GuPnpDmaArm(hal->device) != GU_OWNER_OK) {
			/* Without a completed arm no address may reach the device.
			 * Stop the engine before its next register access. */
			hal->arm_failures++;
			hal->aborted = TRUE;
			GuHalLog(hal, 1, "arm refused; no address was published\n");
		}
	}
	KeMemoryBarrier();
}

/* --------------------------------------------------------------- mmio */

u32 readl(const volatile void *addr)
{
	struct gu_hal *hal = gu_hal_current;
	uintptr_t at = (uintptr_t)addr, base;
	if (!hal)
		return ~0u;
	base = (uintptr_t)hal->bar0;
	if (at < base || at - base > hal->bar0_len) {
		hal->range_faults++;
		return ~0u;
	}
	return GuHalRead32(hal, (u32)(at - base));
}
void writel(u32 value, volatile void *addr)
{
	struct gu_hal *hal = gu_hal_current;
	uintptr_t at = (uintptr_t)addr, base;
	if (!hal || GuHalStopped(hal))
		return;
	base = (uintptr_t)hal->bar0;
	if (!hal->bar0_mapped || at < base || at - base > hal->bar0_len ||
	    hal->bar0_len - (at - base) < 4) {
		hal->range_faults++;
		GuHalLog(hal, 1, "refused register write outside BAR0\n");
		return;
	}
	hal->mmio_writes++;
	GuOsRegWrite(value, addr);
}
/* The ROM window is read a dword at a time through the same bounds as readl. */
void win_memcpy_fromio(void *dst, const void *src, size_t n)
{
	u8 *d = dst;
	const u8 *s = src;
	size_t i;
	for (i = 0; i + 4 <= n; i += 4) {
		u32 value = readl(s + i);
		d[i] = (u8)value;
		d[i + 1] = (u8)(value >> 8);
		d[i + 2] = (u8)(value >> 16);
		d[i + 3] = (u8)(value >> 24);
	}
	if (i < n) {
		u32 value = readl(s + (i & ~(size_t)3));
		for (; i < n; i++)
			d[i] = (u8)(value >> (8 * (i & 3)));
	}
}
void win_module_get(void *module)
{
	UNREFERENCED_PARAMETER(module);
	/* The engine keeps its buffers when firmware never proved quiescent.
	 * Here the owner makes that decision after a completed reset. */
	if (gu_hal_current)
		gu_hal_current->retained = TRUE;
}

/* ------------------------------------------------------ firmware/devres */

int request_firmware(const struct firmware **fw, const char *name, struct device *dev)
{
	struct pci_dev *pdev = (struct pci_dev *)dev;
	struct gu_hal *hal = pdev->wdev;
	const u8 *data = NULL;
	size_t size = 0;
	int index;
	*fw = NULL;
	index = GuOsAssetFind(hal->assets, name, &data, &size);
	if (index < 0)
		return index;
	hal->firmware[index].size = size;
	hal->firmware[index].data = data;
	*fw = &hal->firmware[index];
	return 0;
}
void release_firmware(const struct firmware *fw)
{
	/* Views of storage that lives from PrepareHardware to ReleaseHardware. */
	UNREFERENCED_PARAMETER(fw);
}
void *devres_open_group(struct device *dev, void *id, int flags)
{
	UNREFERENCED_PARAMETER(id);
	UNREFERENCED_PARAMETER(flags);
	return dev;
}
int devres_release_group(struct device *dev, void *id)
{
	UNREFERENCED_PARAMETER(dev);
	UNREFERENCED_PARAMETER(id);
	return 0;
}
