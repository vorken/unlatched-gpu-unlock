/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
#include "../../driver/pnp_chip.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
	unsigned int straps;
	/* Actual first MMIO word from the step-4 hardware record, not a value
	 * constructed from the implementation's expected identity constant. */
	assert(GuPmcChipset(0xb74000a1u) == 0x174u);
	assert(GuPmcIsGa104(0xb74000a1u));
	assert(GuPmcIsGa104(0x174000a1u));
	assert(!GuPmcIsGa104(0x172000a1u)); /* previous test fixture was GA102 */
	assert(!GuPmcIsGa104(0xb72000a1u));
	assert(!GuPmcIsGa104(0xb73000a1u));
	assert(!GuPmcIsGa104(0xb76000a1u));
	assert(!GuPmcIsGa104(0xffffffffu) && !GuPmcIsGa104(0) && !GuPmcIsGa104(0xbadf0012u));
	for (straps=0; straps<8; straps++) {
		assert(GuPmcIsGa104((straps<<29)|0x174000a0u));
		assert(GuPmcIsGa104((straps<<29)|0x174000a1u));
	}
	puts("PASS: captured b74000a1 identifies GA104; chipset mask excludes upper bits and rejects GA102/GA103/GA106");
	return 0;
}
