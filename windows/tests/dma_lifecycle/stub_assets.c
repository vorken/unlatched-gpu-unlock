/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* No firmware is ever requested by the tests that link this. */
#include "../../driver/pnp_txn.h"
int gu_asset_lookup(const char *name, const u8 **data, size_t *size)
{
	(void)name; (void)data; (void)size;
	return -2;
}
