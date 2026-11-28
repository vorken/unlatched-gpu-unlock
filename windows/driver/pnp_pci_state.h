/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_PCI_STATE_H
#define GU_PNP_PCI_STATE_H
#include "pnp_os.h"
#include "pnp_unlock.h"
#include "pnp_handoff.h"

/* PCI snapshots and differences. Only the separate experimental MSI handoff
 * helper writes capabilities; snapshot/observe themselves are read-only. */
#define GU_PCI_BYTES 4096u
struct gu_pci_state {
	struct gu_os_bus *bus;
	u32 *before, *after;	/* GU_PCI_BYTES each */
	u8 *owner;		/* per dword: header, capability or vendor space */
	ULONG bytes;		/* 0x100, or 0x1000 when the bus reads that much */
	BOOLEAN valid;
	struct gu_handoff_record *handoff;
	u16 span_command;	/* Command as found, temporary decode on */
	/* Observations, kept for the record. */
	struct gu_unlock_diff diff[GU_UNLOCK_DIFFS];
	ULONG observations, failed, final_differences;
	ULONG listed, unlisted;
};
/* Read one image. The device must answer the expected identity and header
 * type, or there is no image and no engine. */
NTSTATUS GuPciSnapshot(struct gu_pci_state *State, struct gu_os_bus *Bus);
void GuPciRelease(struct gu_pci_state *State);
/* Read the current image and record every dword that differs from the saved
 * one, with its owner. Returns the number of differing dwords, or ~0u when
 * the image cannot be read. Never writes. */
ULONG GuPciObserve(struct gu_pci_state *State);
/* Record an unavailable final comparison without accessing an unreachable device. */
void GuPciObservationUnavailable(struct gu_pci_state *State);
#endif
