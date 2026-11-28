/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Read-only PCI snapshots and difference classification. The narrow MSI
 * restoration candidate is in pnp_handoff.c, after owner quiescence. This is
 * an explicit departure from the former observe-only capability policy.
 * See UNLOCK-ATTEMPT-0107-REVIEW.txt for the Windows ownership limitation. */
#include "pnp_pci_state.h"

#define GU_PCI_COMMAND 0x04u
#define GU_PCI_STATUS_LIST 0x10u
#define GU_PCI_UNUSED 0xffffffffu
#define GU_PCI_DEVICE 0x249c10deu
#define GU_PCI_HEADER_TYPE 0x007f0000u	/* bits 23:16 of the dword at 0x0C */

_Static_assert(sizeof(struct gu_unlock_status) == 5068, "GULK v2 ABI changed");

static u16 GuPciImage16(const u32 *Image, ULONG Offset)
{
	return (u16)(Image[Offset / 4] >> ((Offset & 2) * 8));
}

/* Mark the dwords the conventional and extended capability lists occupy.
 * Every capability is checked for alignment, overlap and repetition before
 * anything is derived from it. */
static BOOLEAN GuPciClassify(const u32 *Image, ULONG Bytes, u8 *Owner, BOOLEAN *Complete)
{
	u64 seen = 0, occupied = 0;
	u32 ext_seen[32] = {0}, ext_occupied[32] = {0};
	ULONG at, index, length, i, guard = 0;
	*Complete = TRUE;
	if (GuPciImage16(Image, 6) & GU_PCI_STATUS_LIST) {
		at = Image[0x34 / 4] & 0xffu;
		while (at) {
			u32 id, control;
			if (at < 0x40 || at > 0xfc || (at & 3))
				return FALSE;
			index = at / 4;
			if (seen & (1ull << index))
				return FALSE;
			seen |= 1ull << index;
			id = Image[at / 4] & 0xffu;
			if (!id || id == 0xffu)
				return FALSE;
			control = GuPciImage16(Image, at + 2);
			length = 4;
			if (id == 1)						/* power management */
				length = 8;
			if (id == 5)						/* MSI: 32 or 64 bit, with or without masking */
				length = (control & 0x80u) ? ((control & 0x100u) ? 24u : 16u) :
					((control & 0x100u) ? 20u : 12u);
			if (id == 0x11)						/* MSI-X */
				length = 12;
			if (id == 0x09) { /* conventional vendor-specific capability */
				length = control & 0xffu;
				if (length < 3) return FALSE;
				length = (length + 3u) & ~3u;
			}
			if (id == 0x10) {					/* PCI Express endpoint */
				if (!(control & 0xfu))
					return FALSE;
				if (((control >> 4) & 0xfu) <= 1u)
					length = (control & 0xfu) >= 2 ? 0x34u : 0x14u;
				else *Complete = FALSE; /* other port layouts are not parsed */
			}
			if (id != 1 && id != 5 && id != 9 && id != 0x10 && id != 0x11)
				*Complete = FALSE;
			/* Conventional capabilities cannot cross into extended space. */
			if (length > 0x100u - at)
				return FALSE;
			for (i = at; i < at + length; i += 4) {
				index = i / 4;
				if (occupied & (1ull << index))
					return FALSE;
				occupied |= 1ull << index;
			}
			memset(Owner + at / 4, GU_UNLOCK_OWNER_CAPABILITY, length / 4);
			at = (Image[at / 4] >> 8) & 0xffu;
		}
	}
	if (Bytes < GU_PCI_BYTES)
		return TRUE;
	at = 0x100;
	while (at) {
		u32 header, bit;
		if (at < 0x100 || at > GU_PCI_BYTES - 4 || (at & 3) || guard++ == 256)
			return FALSE;
		bit = 1u << ((at / 4) % 32);
		if (ext_seen[(at / 4) / 32] & bit)
			return FALSE;
		ext_seen[(at / 4) / 32] |= bit;
		header = Image[at / 4];
		if (!header || header == ~0u)
			return at == 0x100;				/* no extended capabilities */
		length = 4;
		switch (header & 0xffffu) {
		case 0x0001: /* endpoint AER, including all four header-log dwords */
			length = 0x2c;
			if (at > GU_PCI_BYTES - length) return FALSE;
			/* Optional prefix/flit logs are not parsed. Their uncertain extent
			 * must never be asserted to be outside the capability. */
			if (Image[(at + 0x18) / 4] & 0x00040800u) *Complete = FALSE;
			break;
		case 0x0018: length = 8; break;			/* latency tolerance reporting */
		case 0x001e: length = 16; break;			/* L1 PM substates */
		case 0x0015:					/* resizable BAR: one control per BAR */
			if (at > GU_PCI_BYTES - 12)
				return FALSE;
			i = (Image[(at + 8) / 4] >> 5) & 7u;
			if (!i || i > 6)
				return FALSE;
			length = 4 + i * 8;
			break;
		case 0x000b: /* VSEC length includes both headers and the payload */
			if (at > GU_PCI_BYTES - 8) return FALSE;
			length = (Image[(at + 4) / 4] >> 20) & 0xfffu;
			if (length < 8 || (length & 3u)) return FALSE;
			break;
		default:
			*Complete = FALSE;
			break;
		}
		if (length > GU_PCI_BYTES - at)
			return FALSE;
		for (i = at; i < at + length; i += 4) {
			bit = 1u << ((i / 4) % 32);
			if (ext_occupied[(i / 4) / 32] & bit)
				return FALSE;
			ext_occupied[(i / 4) / 32] |= bit;
		}
		memset(Owner + at / 4, GU_UNLOCK_OWNER_CAPABILITY, length / 4);
		at = (header >> 20) & 0xfffu;
	}
	return TRUE;
}

static void GuPciOwners(struct gu_pci_state *s)
{
	BOOLEAN complete;
	ULONG i;
	/* Only complete, parsed layouts establish which gaps are outside all
	 * capabilities. Unsupported bodies remain unknown; malformed lists label
	 * nothing beyond the fixed header. */
	memset(s->owner, GU_UNLOCK_OWNER_UNKNOWN, GU_PCI_BYTES / 4);
	memset(s->owner, GU_UNLOCK_OWNER_HEADER, 0x10);
	if (!GuPciClassify(s->before, s->bytes, s->owner, &complete))
		memset(s->owner + 0x10, GU_UNLOCK_OWNER_UNKNOWN, GU_PCI_BYTES / 4 - 0x10);
	else if (complete)
		for (i = 0x10; i < s->bytes / 4; i++)
			if (s->owner[i] == GU_UNLOCK_OWNER_UNKNOWN) s->owner[i] = GU_UNLOCK_OWNER_VENDOR;
}

static ULONG GuPciRank(u8 Owner)
{
	return Owner ? (ULONG)Owner - 1u : 3u;
}

/* One difference, by dword offset: header first, then capability, then the
 * vendor's space. The list holds GU_UNLOCK_DIFFS entries; when it is full, a
 * difference of a more important owner still displaces the last one. */
static void GuPciNote(struct gu_pci_state *s, ULONG Dword)
{
	u8 owner = s->owner[Dword / 4];
	ULONG rank = GuPciRank(owner), at, i;
	for (i = 0; i < s->listed && s->diff[i].Offset != Dword; i++)
		;
	if (i < s->listed) {
		s->diff[i].After = s->after[Dword / 4];	/* what it is at the latest comparison */
		return;
	}
	for (at = 0; at < s->listed; at++) {
		ULONG other = GuPciRank((u8)s->diff[at].Owner);
		if (rank < other || (rank == other && s->diff[at].Offset > Dword))
			break;
	}
	if (s->listed == GU_UNLOCK_DIFFS) {
		if (at == GU_UNLOCK_DIFFS) {
			s->unlisted++;
			return;
		}
		s->unlisted++;
		s->listed--;
	}
	for (i = s->listed; i > at; i--)
		s->diff[i] = s->diff[i - 1];
	s->diff[at].Offset = Dword;
	s->diff[at].Before = s->before[Dword / 4];
	s->diff[at].After = s->after[Dword / 4];
	s->diff[at].Owner = owner;
	s->listed++;
}

NTSTATUS GuPciSnapshot(struct gu_pci_state *s, struct gu_os_bus *bus)
{
	ULONG got, i;
	RtlZeroMemory(s, sizeof(*s));
	if (!bus)
		return STATUS_INVALID_PARAMETER;
	s->bus = bus;
	s->before = (u32 *)GuOsAlloc(GU_PCI_BYTES);
	s->after = (u32 *)GuOsAlloc(GU_PCI_BYTES);
	s->owner = (u8 *)GuOsAlloc(GU_PCI_BYTES / 4);
	if (!s->before || !s->after || !s->owner) {
		GuPciRelease(s);
		return STATUS_INSUFFICIENT_RESOURCES;
	}
	for (i = 0; i < GU_UNLOCK_DIFFS; i++)
		s->diff[i].Offset = GU_PCI_UNUSED;
	memset(s->before, 0xff, GU_PCI_BYTES);
	got = GuOsConfigSpace(bus, 0, s->before, GU_PCI_BYTES);
	if (got < 0x100) {
		GuPciRelease(s);
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	}
	s->bytes = got >= GU_PCI_BYTES ? GU_PCI_BYTES : 0x100;
	/* Not the device this driver was built for, or not a type 0 header: no
	 * image, and no engine. */
	if (s->before[0] != GU_PCI_DEVICE || (s->before[0x0c / 4] & GU_PCI_HEADER_TYPE)) {
		GuPciRelease(s);
		return STATUS_DEVICE_CONFIGURATION_ERROR;
	}
	s->span_command = GuPciImage16(s->before, GU_PCI_COMMAND);
	GuPciOwners(s);
	s->valid = TRUE;
#ifdef GU_UNLOCK_BUILD
	{
		NTSTATUS status = GuPciHandoffPrepare(s);
		if (status != STATUS_SUCCESS) s->valid = FALSE;
		return status;
	}
#else
	return STATUS_SUCCESS;
#endif
}

void GuPciRelease(struct gu_pci_state *s)
{
	if (!s)
		return;
	GuOsFree(s->before);
	GuOsFree(s->after);
	GuOsFree(s->owner);
	GuOsFree(s->handoff);
	RtlZeroMemory(s, sizeof(*s));
}

ULONG GuPciObserve(struct gu_pci_state *s)
{
	ULONG i, differing = 0;
	if (!s || !s->valid)
		return ~0u;
	s->observations++;
	s->final_differences = ~0u;
	memset(s->after, 0xff, GU_PCI_BYTES);
	/* It must still be the same device. An image that cannot be read, or
	 * is not the one taken, is reported as such rather than compared. */
	if (GuOsConfigSpace(s->bus, 0, s->after, GU_PCI_BYTES) < s->bytes || s->after[0] != s->before[0]) {
		s->failed++;
		if (s->handoff) {
			s->handoff->FinalReadStatus = (ULONG)STATUS_DEVICE_CONFIGURATION_ERROR;
			s->handoff->ImageValid &= ~GU_HANDOFF_FINAL;
		}
		return ~0u;
	}
	/* This list and its per-owner counts describe this successful comparison,
	 * not a union of transient differences from earlier observations. */
	s->listed = s->unlisted = 0;
	for (i = 0; i < GU_UNLOCK_DIFFS; i++) {
		RtlZeroMemory(&s->diff[i], sizeof(s->diff[i]));
		s->diff[i].Offset = GU_PCI_UNUSED;
	}
	for (i = 0; i < s->bytes / 4; i++) {
		/* The Command register has its own fields in the record: the span's
		 * own decode bit lives in it. */
		if (i == GU_PCI_COMMAND / 4)
			continue;
		if (s->before[i] != s->after[i]) {
			differing++;
			GuPciNote(s, i * 4);
		}
	}
	s->final_differences = differing;
	if (s->handoff) {
		struct gu_handoff_record *r = s->handoff;
		u64 now = GuOsClockUs();
		RtlCopyMemory(r->Final, s->after, GU_PCI_BYTES);
		r->ImageValid |= GU_HANDOFF_FINAL;
		r->FinalReadStatus = (ULONG)STATUS_SUCCESS;
		r->FinalDifferences = differing;
		if (r->Offset) r->ControlFinal = GuPciImage16(s->after, r->Offset + 2);
		r->TimeLo = (ULONG)now; r->TimeHi = (ULONG)(now >> 32);
	}
	return differing;
}

void GuPciObservationUnavailable(struct gu_pci_state *s)
{
	if (!s || !s->valid) return;
	s->observations++;
	s->failed++;
	s->final_differences = ~0u;
	if (s->handoff) {
		s->handoff->FinalReadStatus = (ULONG)STATUS_DEVICE_NOT_READY;
		s->handoff->ImageValid &= ~GU_HANDOFF_FINAL;
	}
}
