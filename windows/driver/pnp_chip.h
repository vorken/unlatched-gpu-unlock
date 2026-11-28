/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GU_PNP_CHIP_H
#define GU_PNP_CHIP_H
/* PMC_BOOT_0 chipset is bits 28:20; bits 31:29 are not part of the ID.
 * Nouveau nvkm/engine/device/base.c uses mask 0x1ff00000 and maps 0x174
 * to GA104, 0x172 to GA102. The laptop's captured raw word is b74000a1.
 * Keep this helper independent of OS types for the direct regression test. */
static inline unsigned int GuPmcChipset(unsigned int boot0)
{ return (boot0 & 0x1ff00000u) >> 20; }
static inline int GuPmcIsGa104(unsigned int boot0)
{ return GuPmcChipset(boot0) == 0x174u; }
#endif
