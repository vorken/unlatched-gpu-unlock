/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Reset-free, synchronous DMA Fill diagnostic. No buffers, DMA transfers,
 * firmware, polling, header writes or register writes. Adapter acquisition
 * itself is an unverified compatibility experiment with the NVIDIA stack. */
#include "pnp_readiness.h"
#include "pnp_chip.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"
typedef struct _GU_READINESS {
	WDFDEVICE device;
	WDFWAITLOCK lock;
	WDFDMAENABLER adapter;
	struct gu_os_bus *bus;
	struct gu_os_bar0 *mapping;
	void *bar0;
	size_t bar0_bytes;
	ULONG cycle, epoch, mapped_bar;
	NTSTATUS bus_status, map_status, adapter_status, write_status;
	BOOLEAN prepared, powered, removed, fill_seen;
	struct gu_readiness_record record;
} GU_READINESS;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_READINESS, GuGetReadiness);
typedef struct _GU_READINESS_LINK { WDFDEVICE device; } GU_READINESS_LINK;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GU_READINESS_LINK, GuReadinessLink);
static EVT_WDF_DMA_ENABLER_FILL GuReadinessFill;
static EVT_WDF_DMA_ENABLER_FLUSH GuReadinessFlush;
static void GuReadinessTime(u64 t, ULONG *lo, ULONG *hi)
{ *lo = (ULONG)t; *hi = (ULONG)(t >> 32); }
static void GuReadinessDropResources(GU_READINESS *o)
{
	GuOsBar0Unmap(o->mapping); o->mapping = NULL; o->bar0 = NULL; o->bar0_bytes = 0;
	GuOsBusRelease(o->bus); o->bus = NULL;
	o->prepared = o->powered = FALSE;
}
NTSTATUS GuReadinessInitialize(WDFDEVICE Device)
{
	WDF_OBJECT_ATTRIBUTES a;
	GU_READINESS *o;
	NTSTATUS status;
	WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_READINESS);
	status = WdfObjectAllocateContext(Device, &a, (PVOID *)&o);
	if (status == STATUS_OBJECT_NAME_EXISTS) return STATUS_INVALID_DEVICE_STATE;
	if (!NT_SUCCESS(status)) return status;
	o->device = Device;
	o->bus_status = o->map_status = o->adapter_status = o->write_status = STATUS_DEVICE_NOT_READY;
	o->record.Magic = GU_READY_MAGIC;
	o->record.Version = GU_READY_VERSION;
	o->record.SampleBytes = sizeof(struct gu_readiness_sample);
	o->record.Capacity = GU_READY_CAPACITY;
	GuReadinessTime(GuOsClockUs(), &o->record.LoadTimeLo, &o->record.LoadTimeHi);
	WDF_OBJECT_ATTRIBUTES_INIT(&a); a.ParentObject = Device;
	return WdfWaitLockCreate(&a, &o->lock);
}
void GuReadinessCleanup(WDFDEVICE Device)
{
	/* WDF has already cleaned up children, including the adapter and lock.
	 * No child method or callback-producing deletion is legal here. */
	GuReadinessDropResources(GuGetReadiness(Device));
}
static BOOLEAN GuReadinessRead(GU_READINESS *o, struct gu_readiness_sample *s,
	ULONG offset, void *buffer, ULONG bytes)
{
	RtlZeroMemory(buffer, bytes);
	if (GuOsConfigRead(o->bus, offset, buffer, bytes) == bytes) return TRUE;
	RtlZeroMemory(buffer, bytes);
	if (s->ReadFailureOffset == ~0u) s->ReadFailureOffset = offset;
	return FALSE;
}
static void GuReadinessCaps(GU_READINESS *o, struct gu_readiness_sample *s)
{
	u8 offset;
	u16 header, pm;
	u32 caps;
	u64 seen = 0, bit;
	if (!(s->Valid & GU_RD_VALID_STATUS) || !(s->PciStatus & 0x10)) return;
	if (!GuReadinessRead(o, s, 0x34, &offset, sizeof(offset))) goto malformed;
	while (offset) {
		if (offset < 0x40 || offset > 0xfc || (offset & 3)) goto malformed;
		bit = 1ull << (offset / 4);
		if (seen & bit) goto malformed;
		seen |= bit;
		if (!GuReadinessRead(o, s, offset, &header, sizeof(header))) goto malformed;
		if ((header & 0xff) == 1) {
			if (offset > 0xf8 || s->PmOffset) goto malformed;
			s->PmOffset = offset;
			if (GuReadinessRead(o, s, offset + 4u, &pm, sizeof(pm))) {
				s->PmCsr = pm; s->Valid |= GU_RD_VALID_PMCSR;
			}
		}
		if ((header & 0xff) == 0x10) {
			if (offset > 0xf8 || s->PcieOffset) goto malformed;
			s->PcieOffset = offset;
			if (GuReadinessRead(o, s, offset + 4u, &caps, sizeof(caps))) {
				s->PcieDeviceCaps = caps; s->Valid |= GU_RD_VALID_PCIE;
			}
		}
		offset = (u8)(header >> 8);
	}
	return;
malformed:
	s->Flags |= GU_RD_BAD_CAP_LIST;
}
static ULONG GuReadinessGate(GU_READINESS *o, const struct gu_readiness_sample *s, BOOLEAN mmio)
{
	ULONG required = GU_RD_VALID_ID | GU_RD_VALID_COMMAND | GU_RD_VALID_STATUS | GU_RD_VALID_BARS;
	if (o->removed) return GU_RD_REMOVED;
	if (!mmio) return GU_RD_NOT_REQUESTED;
	if (!o->prepared || !o->powered) return GU_RD_NOT_D0;
	if (!o->adapter || !NT_SUCCESS(o->adapter_status)) return GU_RD_NO_ADAPTER;
	if (o->fill_seen) return GU_RD_REPEAT_FILL;
	if ((s->Valid & required) != required || s->Identity != 0x249c10deu ||
	    s->Command == 0xffffu || s->PciStatus == 0xffffu || (s->Flags & GU_RD_BAD_CAP_LIST))
		return GU_RD_CONFIG_INVALID;
	if (!(s->Command & GU_PCI_COMMAND_MEMORY)) return GU_RD_DECODE_OFF;
	if (!(s->Valid & GU_RD_VALID_PMCSR) || s->PmCsr == 0xffffu) return GU_RD_PM_UNKNOWN;
	if (s->PmCsr & 3) return GU_RD_PM_NOT_D0;
	if (!o->mapping || !o->bar0 || o->bar0_bytes < GU_FEAT_SS1_OFFSET + sizeof(u32))
		return GU_RD_NO_MAPPING;
	if (s->Bars[0] != o->mapped_bar) return GU_RD_BAR_CHANGED;
	return GU_RD_READ;
}
static BOOLEAN GuReadinessInaccessible(ULONG value)
{ return value == ~0u || (value & 0xffff0000u) == 0xbadf0000u; }
static ULONG GuReadinessReg(GU_READINESS *o, ULONG offset)
{ return GuOsRegRead((const volatile u8 *)o->bar0 + offset); }
static void GuReadinessEntry(GU_READINESS *o, struct gu_readiness_sample *s)
{
	struct gpu_unlock_gfw_sample gfw;
	int result;
	s->Chip = GuReadinessReg(o, 0); s->Valid |= GU_RD_CHIP_SAMPLED;
	s->EntryAssessment = GU_RD_INACCESSIBLE;
	if (!s->Chip || GuReadinessInaccessible(s->Chip)) return;
	s->Valid |= GU_RD_CHIP_READABLE;
	if (!GuPmcIsGa104(s->Chip)) { s->EntryAssessment = GU_RD_WRONG_CHIP; return; }
	s->GfwPlm = GuReadinessReg(o, GU_GFW_PLM_OFFSET);
	s->GfwBoot = GuReadinessReg(o, GU_GFW_BOOT_OFFSET);
	s->GfwCpuctl = GuReadinessReg(o, GU_GFW_CPUCTL_OFFSET);
	s->FeaturePlm = GuReadinessReg(o, GU_FEAT_PLM_OFFSET);
	s->Ss0 = GuReadinessReg(o, GU_FEAT_SS0_OFFSET);
	s->Ss1 = GuReadinessReg(o, GU_FEAT_SS1_OFFSET);
	s->Wpr2Hi = GuReadinessReg(o, 0x001fa828u);
	s->Valid |= GU_RD_ENTRY_SAMPLED;
	gfw.config_ok = true; gfw.plm = s->GfwPlm; gfw.boot = s->GfwBoot; gfw.cpuctl = s->GfwCpuctl;
	result = gpu_unlock_gfw_assess(&gfw); s->GfwResult = (ULONG)result;
	if (GuReadinessInaccessible(s->GfwPlm) || GuReadinessInaccessible(s->GfwBoot) ||
	    GuReadinessInaccessible(s->GfwCpuctl) || GuReadinessInaccessible(s->FeaturePlm) ||
	    GuReadinessInaccessible(s->Ss0) || GuReadinessInaccessible(s->Ss1) ||
	    GuReadinessInaccessible(s->Wpr2Hi)) return;
	s->Valid |= GU_RD_ENTRY_READABLE;
	if (!result) s->Valid |= GU_RD_GFW_READY;
	if (!(s->Wpr2Hi >> 4)) s->Valid |= GU_RD_WPR2_DOWN;
	if (s->Ss0 == 0x88888888u && s->Ss1 == 8) s->Valid |= GU_RD_SELECTORS_UNLOCKED;
	if (result) s->EntryAssessment = GU_RD_GFW_RUNNING;
	else if (s->Wpr2Hi >> 4) s->EntryAssessment = GU_RD_WPR2_UP;
	else if (s->Valid & GU_RD_SELECTORS_UNLOCKED) s->EntryAssessment = GU_RD_ALREADY_UNLOCKED;
	else if (!(s->Valid & GU_RD_VALID_PCIE) || !(s->PcieDeviceCaps & (1u << 28)))
		s->EntryAssessment = GU_RD_FLR_UNCONFIRMED;
	else s->EntryAssessment = GU_RD_CANDIDATE;
}
static void GuReadinessCapture(GU_READINESS *o, ULONG event, ULONG state, BOOLEAN config, BOOLEAN mmio)
{
	DECLARE_CONST_UNICODE_STRING(valueName, L"Record");
	struct gu_readiness_sample s;
	WDFKEY key = NULL;
	u16 word;
	unsigned i;
	BOOLEAN bars = TRUE;
	RtlZeroMemory(&s, sizeof(s));
	s.Sequence = ++o->record.Sequence; s.Cycle = o->cycle; s.Event = event; s.PowerState = state;
	GuReadinessTime(GuOsClockUs(), &s.TimeLo, &s.TimeHi);
	s.ReadFailureOffset = ~0u; s.Chip = ~0u; s.GfwResult = (ULONG)-ENODEV;
	s.GfwPlm = s.GfwBoot = s.GfwCpuctl = s.FeaturePlm = s.Ss0 = s.Ss1 = s.Wpr2Hi = ~0u;
	s.BusStatus = (ULONG)o->bus_status; s.MapStatus = (ULONG)o->map_status;
	s.PreviousWriteStatus = (ULONG)o->write_status; s.AdapterStatus = (ULONG)o->adapter_status;
	s.D0Epoch = o->epoch; s.DmaProfile = (ULONG)WdfDmaProfilePacket;
	s.AddressWidth = 32; s.DmaVersion = 3; s.MaxLength = 16u * 1024u * 1024u;
	s.Flags = (o->prepared ? GU_RD_PREPARED : 0) | (o->powered ? GU_RD_POWERED : 0) |
		(o->removed ? GU_RD_IS_REMOVED : 0) | (o->adapter ? GU_RD_ADAPTER_PRESENT : 0);
	if (config && o->bus && !o->removed) {
		if (GuReadinessRead(o, &s, 0, &s.Identity, sizeof(s.Identity))) s.Valid |= GU_RD_VALID_ID;
		if (GuReadinessRead(o, &s, 4, &word, sizeof(word))) { s.Command = word; s.Valid |= GU_RD_VALID_COMMAND; }
		if (GuReadinessRead(o, &s, 6, &word, sizeof(word))) { s.PciStatus = word; s.Valid |= GU_RD_VALID_STATUS; }
		for (i = 0; i < 6; i++)
			if (!GuReadinessRead(o, &s, 0x10u + 4u * i, &s.Bars[i], sizeof(s.Bars[i]))) bars = FALSE;
		if (bars) s.Valid |= GU_RD_VALID_BARS;
		GuReadinessCaps(o, &s);
	}
	s.BarSkip = GuReadinessGate(o, &s, mmio);
	if (s.BarSkip == GU_RD_READ) GuReadinessEntry(o, &s);
	GuReadinessTime(GuOsClockUs(), &s.EndLo, &s.EndHi);
	o->record.Latest = s;
	if (o->record.Count < GU_READY_CAPACITY) o->record.Samples[o->record.Count++] = s;
	else if (o->record.Dropped != ~0u) o->record.Dropped++;
	o->write_status = GuOsDeviceSubkey(o->device, L"GpuUnlockReadiness", &key);
	if (NT_SUCCESS(o->write_status)) {
		o->write_status = WdfRegistryAssignValue(key, &valueName, REG_BINARY, (ULONG)sizeof(o->record), &o->record);
		WdfRegistryClose(key);
	}
}
NTSTATUS GuReadinessPrepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
	GU_READINESS *o = GuGetReadiness(Device);
	WDF_DMA_ENABLER_CONFIG c;
	WDF_OBJECT_ATTRIBUTES a;
	WdfWaitLockAcquire(o->lock, NULL);
	/* ReleaseHardware normally deleted the previous adapter. This fallback
	 * also prevents leaks on a repeated prepare in the offline fault model. */
	if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
	GuReadinessDropResources(o);
	o->cycle++; o->fill_seen = FALSE;
	o->bus_status = o->map_status = o->adapter_status = STATUS_DEVICE_NOT_READY;
	if (!o->removed) {
		o->bus_status = GuOsBusAcquire(Device, &o->bus);
		if (NT_SUCCESS(o->bus_status) &&
		    GuOsConfigRead(o->bus, 0x10, &o->mapped_bar, sizeof(o->mapped_bar)) == sizeof(o->mapped_bar))
			o->map_status = GuOsBar0Map(Device, Raw, Translated, o->mapped_bar, &o->mapping, &o->bar0, &o->bar0_bytes);
		o->prepared = TRUE;
	}
	GuReadinessCapture(o, GU_RD_PRE_ADAPTER, 0, TRUE, FALSE);
	if (!o->removed) {
		WdfDeviceSetAlignmentRequirement(Device, PAGE_SIZE - 1);
		WDF_DMA_ENABLER_CONFIG_INIT(&c, WdfDmaProfilePacket, 16u * 1024u * 1024u);
		c.AddressWidthOverride = 32; c.WdmDmaVersionOverride = 3;
		c.EvtDmaEnablerFill = GuReadinessFill; c.EvtDmaEnablerFlush = GuReadinessFlush;
		WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a, GU_READINESS_LINK);
		o->adapter_status = WdfDmaEnablerCreate(Device, &c, &a, &o->adapter);
		if (NT_SUCCESS(o->adapter_status)) GuReadinessLink(o->adapter)->device = Device;
	}
	GuReadinessCapture(o, GU_RD_POST_ADAPTER, 0, TRUE, FALSE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuReadinessFill(WDFDMAENABLER Adapter)
{
	GU_READINESS *o = GuGetReadiness(GuReadinessLink(Adapter)->device);
	WdfWaitLockAcquire(o->lock, NULL);
	GuReadinessCapture(o, GU_RD_FILL, 0, TRUE, TRUE);
	/* Only the first Fill of a prepare cycle may sample MMIO. Resume/repeated
	 * Fill events cannot become an accidental post-NVIDIA observation. */
	o->fill_seen = TRUE;
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuReadinessEvent(WDFDEVICE Device, ULONG event, ULONG state)
{
	GU_READINESS *o = GuGetReadiness(Device);
	WdfWaitLockAcquire(o->lock, NULL);
	if (event == GU_RD_D0_ENTRY && !o->removed) { o->powered = TRUE; o->epoch++; }
	if (event == GU_RD_SURPRISE) o->removed = TRUE;
	if (event == GU_RD_D0_EXIT || event == GU_RD_SURPRISE || event == GU_RD_FLUSH) o->powered = FALSE;
	if (event == GU_RD_RELEASE) {
		if (o->adapter) { WdfObjectDelete(o->adapter); o->adapter = NULL; }
		GuReadinessDropResources(o);
	}
	GuReadinessCapture(o, event, state, event == GU_RD_D0_ENTRY, FALSE);
	WdfWaitLockRelease(o->lock);
	return STATUS_SUCCESS;
}
static NTSTATUS GuReadinessFlush(WDFDMAENABLER Adapter)
{ return GuReadinessEvent(GuReadinessLink(Adapter)->device, GU_RD_FLUSH, 0); }
NTSTATUS GuReadinessD0Entry(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuReadinessEvent(d, GU_RD_D0_ENTRY, (ULONG)s); }
NTSTATUS GuReadinessD0Exit(WDFDEVICE d, WDF_POWER_DEVICE_STATE s)
{ return GuReadinessEvent(d, GU_RD_D0_EXIT, (ULONG)s); }
NTSTATUS GuReadinessRelease(WDFDEVICE d, WDFCMRESLIST translated)
{ UNREFERENCED_PARAMETER(translated); return GuReadinessEvent(d, GU_RD_RELEASE, 0); }
void GuReadinessSurprise(WDFDEVICE d)
{ (void)GuReadinessEvent(d, GU_RD_SURPRISE, 0); }
NTSTATUS GuReadinessQueryStop(WDFDEVICE d)
{ return GuReadinessEvent(d, GU_RD_QUERY_STOP, 0); }
NTSTATUS GuReadinessQueryRemove(WDFDEVICE d)
{ return GuReadinessEvent(d, GU_RD_QUERY_REMOVE, 0); }
