/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Host leaves of pnp_os.h for the provider tests. Nothing here is part of a
 * driver: the device is the simulated GA104 and OS services are counters, a
 * virtual clock and a configuration-space array. Never linked into a driver. */
#ifndef GU_FAKE_OS_H
#define GU_FAKE_OS_H
#include "../../driver/pnp_os.h"
#include "wdf.h"
extern int fake_os_alloc_fail_after;
extern int fake_bus_available, fake_assets_available, fake_bar0_available;
extern unsigned long fake_config_reads, fake_bar0_maps, fake_bar0_unmaps;
extern unsigned long fake_os_allocs, fake_asset_loads, fake_dbg_lines;
extern uint64_t fake_clock_us, fake_clock_jump_us, fake_delay_total;
extern unsigned fake_boot_id;
extern unsigned long fake_delay_calls;
extern int fake_config_short_at;
/* When set, a read of a whole 4 KiB configuration image fails. */
extern int fake_config_long_fail;
/* UTC time the fake reports to the driver (FILETIME). 0: one second after boot. */
extern uint64_t fake_now_filetime;
/* The token's marker file. What a case leaves in it survives to the next
 * load of the same process, as a file survives to the next boot. */
extern char fake_marker[GU_MARKER_BYTES];
extern int fake_marker_present, fake_marker_corrupt;
extern unsigned long fake_marker_bytes;
extern unsigned long fake_marker_writes, fake_marker_reads;
extern NTSTATUS fake_marker_write_status, fake_marker_read_status;
/* The BAR0 descriptor GuOsBar0Map must select, and what mapping it gets. */
extern PHYSICAL_ADDRESS fake_bar0_physical;
extern void *fake_bar0_virtual;
extern u32 (*fake_reg_read)(const volatile void *);
extern void (*fake_reg_write)(u32, volatile void *);
extern void (*fake_on_delay)(void);
extern int fake_dbg_capture;
/* Name of the test case running, for diagnostics. */
extern const char *fake_case;
extern char fake_dbglog[1 << 16];
#endif

extern u64 fake_shutdown_time;
extern NTSTATUS fake_shutdown_status;
extern unsigned fake_shutdown_reads;
