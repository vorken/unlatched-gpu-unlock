/* Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained. */
/* SPDX-License-Identifier: GPL-2.0-only */
/* Cold admission in the owner/provider's first Fill. A temporary MSE span
 * uses the already tested, experimental Command-word transport. Resetting
 * the GPU is never an admission fallback. In the unlock-attempt build alone,
 * a ready entry hands the open span to the bound engine before the restore. */
#include "pnp_cold.h"
#include "pnp_chip.h"
#include "../../kernel/gpu_unlock/gfw_eval.h"

struct gu_cold_config { u32 id, bars[6]; u16 command, pm; };
static BOOLEAN GuColdAccess(struct gu_cold *c, BOOLEAN cleanup)
{
    return c->prepared && InterlockedCompareExchange(&c->powered, 0, 0) && c->bus &&
        !InterlockedCompareExchange(&c->removed, 0, 0) &&
        (cleanup || !InterlockedCompareExchange(&c->cancelled, 0, 0));
}
static BOOLEAN GuColdRead(struct gu_cold *c, ULONG at, void *p, ULONG n, BOOLEAN cleanup)
{
    return GuColdAccess(c, cleanup) && GuOsConfigRead(c->bus, at, p, n) == n;
}
/* Parse the conventional capability list with a cycle/size bound. PM D0 is
 * required; FLR support is not an admission requirement for a no-reset path. */
static BOOLEAN GuColdConfig(struct gu_cold *c, struct gu_cold_config *s, BOOLEAN mse, BOOLEAN cleanup)
{
    u16 status = 0, header = 0;
    u8 at = 0;
    u64 visited = 0, bit;
    unsigned i;
    BOOLEAN pm = FALSE;
    RtlZeroMemory(s, sizeof(*s));
    if (!GuColdRead(c, 0, &s->id, 4, cleanup) || s->id != 0x249c10deu ||
        !GuColdRead(c, 4, &s->command, 2, cleanup) || s->command == 0xffffu ||
        !GuColdRead(c, 6, &status, 2, cleanup) || status == 0xffffu || !(status & 0x10u)) return FALSE;
    for (i = 0; i < 6; i++)
        if (!GuColdRead(c, 0x10u + i * 4u, &s->bars[i], 4, cleanup) || s->bars[i] != c->bars[i]) return FALSE;
    if (!c->bar0 || c->bar0_bytes < GU_FEAT_SS1_OFFSET + sizeof(u32) ||
        !GuColdRead(c, 0x34, &at, 1, cleanup)) return FALSE;
    while (at) {
        if (at < 0x40 || at > 0xfc || (at & 3)) return FALSE;
        bit = 1ull << (at / 4);
        if (visited & bit) return FALSE;
        visited |= bit;
        if (!GuColdRead(c, at, &header, 2, cleanup)) return FALSE;
        if ((header & 0xffu) == 1) {
            if (pm || at > 0xf8 || !GuColdRead(c, at + 4u, &s->pm, 2, cleanup) || s->pm == 0xffffu) return FALSE;
            pm = TRUE;
        }
        at = (u8)(header >> 8);
    }
    return pm && !(s->pm & 3u) && (!mse || (s->command & GU_PCI_COMMAND_MEMORY));
}
static BOOLEAN GuColdInaccessible(u32 v)
{ return v == ~0u || (v & 0xffff0000u) == 0xbadf0000u; }
static BOOLEAN GuColdReg(struct gu_cold *c, ULONG at, ULONG *v)
{
    if (!GuColdAccess(c, FALSE)) return FALSE;
    *v = GuOsRegRead((const volatile u8 *)c->bar0 + at);
    c->status.MmioReads++;
    return TRUE;
}
/* The sole write site: never include PCI Status or write other header bits. */
static NTSTATUS GuColdCommand(struct gu_cold *c, u16 command, ULONG *bytes,
    ULONG flag, BOOLEAN cleanup)
{
    *bytes = 0;
    if (!GuColdAccess(c, cleanup)) return STATUS_DEVICE_NOT_READY;
    if (!c->bus->interface.SetBusData) return STATUS_NOT_SUPPORTED;
    c->status.Flags |= flag;
    *bytes = c->bus->interface.SetBusData(c->bus->interface.Context,
        PCI_WHICHSPACE_CONFIG, &command, 4, sizeof(command));
    return *bytes == sizeof(command) ? STATUS_SUCCESS : STATUS_DATA_ERROR;
}
void GuColdInitialize(struct gu_cold *c)
{
    RtlZeroMemory(c, sizeof(*c));
    c->status.Magic = GU_COLD_MAGIC; c->status.Version = GU_COLD_VERSION;
    c->status.Bytes = sizeof(c->status);
    c->status.OriginalCommand = c->status.EnabledCommand = c->status.RestoredCommand = ~0u;
    c->status.EnableStatus = c->status.RestoreStatus = c->status.JournalStatus = (ULONG)STATUS_DEVICE_NOT_READY;
    c->status.Chip = c->status.GfwPlm = c->status.GfwBoot = c->status.GfwCpuctl = ~0u;
    c->status.FeaturePlm = c->status.Ss0 = c->status.Ss1 = c->status.Wpr2Hi = ~0u;
    c->status.GfwResult = (ULONG)-ENODEV;
}
void GuColdBeginPrepare(struct gu_cold *c)
{
    if (c->prepares != ~0u) c->prepares++;
}
void GuColdPrepare(struct gu_cold *c, struct gu_os_bus *bus, void *bar0, size_t bytes, const u32 *bars)
{
    c->bus = bus; c->bar0 = bar0; c->bar0_bytes = bytes;
    RtlCopyMemory(c->bars, bars, sizeof(c->bars));
    c->prepared = TRUE;
    (void)InterlockedExchange(&c->powered, 0);
    if (!c->removed) (void)InterlockedExchange(&c->cancelled, 0);
}
void GuColdPowerUp(struct gu_cold *c)
{
    if (c->prepared && !c->removed) {
        (void)InterlockedExchange(&c->powered, 1);
        (void)InterlockedExchange(&c->cancelled, 0);
    }
}
void GuColdCancel(struct gu_cold *c, BOOLEAN removed, BOOLEAN lost)
{
    if (removed) (void)InterlockedExchange(&c->removed, 1);
    if (lost) (void)InterlockedExchange(&c->powered, 0);
    (void)InterlockedExchange(&c->cancelled, 1);
}
void GuColdRelease(struct gu_cold *c)
{
    GuColdCancel(c, FALSE, TRUE);
    c->prepared = FALSE; c->bus = NULL; c->bar0 = NULL; c->bar0_bytes = 0;
}
BOOLEAN GuColdReachable(struct gu_cold *c)
{
    return GuColdAccess(c, TRUE);
}
static void GuColdEntry(struct gu_cold *c)
{
    struct gu_cold_config config;
    struct gpu_unlock_gfw_sample gfw;
    u64 start, now, elapsed;
    ULONG pause;
    c->status.Result = GU_COLD_CANCELLED;
    if (!GuColdReg(c, 0, &c->status.Chip)) return;
    c->status.Result = GU_COLD_INACCESSIBLE;
    if (!c->status.Chip || GuColdInaccessible(c->status.Chip)) return;
    if (!GuPmcIsGa104(c->status.Chip)) { c->status.Result = GU_COLD_WRONG_CHIP; return; }
    start = GuOsClockUs();
    for (;;) {
        now = GuOsClockUs();
        elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
        c->status.ElapsedLo = (ULONG)elapsed; c->status.ElapsedHi = (ULONG)(elapsed >> 32);
        if (elapsed >= GU_GFW_TIMEOUT_US || c->status.Polls >= 2051u) {
            c->status.Result = GU_COLD_GFW_TIMEOUT; return;
        }
        if (!GuColdConfig(c, &config, TRUE, FALSE) ||
            config.command != (c->status.OriginalCommand | GU_PCI_COMMAND_MEMORY)) {
            c->status.Result = c->cancelled || c->removed ? GU_COLD_CANCELLED : GU_COLD_CONFIG_FAILED; return;
        }
        now = GuOsClockUs();
        if (now < start || now - start >= GU_GFW_TIMEOUT_US) {
            c->status.Result = GU_COLD_GFW_TIMEOUT; return;
        }
        if (!GuColdReg(c, GU_GFW_PLM_OFFSET, &c->status.GfwPlm) ||
            !GuColdReg(c, GU_GFW_BOOT_OFFSET, &c->status.GfwBoot) ||
            !GuColdReg(c, GU_GFW_CPUCTL_OFFSET, &c->status.GfwCpuctl)) {
            c->status.Result = GU_COLD_CANCELLED; return;
        }
        c->status.Polls++;
        if (GuColdInaccessible(c->status.GfwPlm) || GuColdInaccessible(c->status.GfwBoot) ||
            GuColdInaccessible(c->status.GfwCpuctl)) { c->status.Result = GU_COLD_INACCESSIBLE; return; }
        gfw.config_ok = true; gfw.plm = c->status.GfwPlm; gfw.boot = c->status.GfwBoot; gfw.cpuctl = c->status.GfwCpuctl;
        c->status.GfwResult = (ULONG)gpu_unlock_gfw_assess(&gfw);
        if (c->status.GfwResult == 0) break;
        if ((LONG)c->status.GfwResult != -EAGAIN) { c->status.Result = GU_COLD_INACCESSIBLE; return; }
        now = GuOsClockUs(); elapsed = now >= start ? now - start : GU_GFW_TIMEOUT_US;
        if (elapsed >= GU_GFW_TIMEOUT_US) { c->status.Result = GU_COLD_GFW_TIMEOUT; return; }
        pause = (ULONG)(GU_GFW_TIMEOUT_US - elapsed); if (pause > 1000u) pause = 1000u;
        if (!GuColdAccess(c, FALSE)) { c->status.Result = GU_COLD_CANCELLED; return; }
        GuOsDelayUs(pause);
    }
    if (!GuColdReg(c, GU_FEAT_PLM_OFFSET, &c->status.FeaturePlm) ||
        !GuColdReg(c, GU_FEAT_SS0_OFFSET, &c->status.Ss0) ||
        !GuColdReg(c, GU_FEAT_SS1_OFFSET, &c->status.Ss1) ||
        !GuColdReg(c, 0x001fa828u, &c->status.Wpr2Hi)) { c->status.Result = GU_COLD_CANCELLED; return; }
    c->status.Result = GU_COLD_INACCESSIBLE;
    if ((c->status.FeaturePlm & 0xffff0000u) == 0xbadf0000u || GuColdInaccessible(c->status.Ss0) ||
        GuColdInaccessible(c->status.Ss1) || GuColdInaccessible(c->status.Wpr2Hi)) return;
    if (c->status.FeaturePlm == ~0u || (c->status.Ss0 == 0x88888888u && c->status.Ss1 == 8)) {
        c->status.Result = GU_COLD_ALREADY_OPEN; return;
    }
    if (c->status.Wpr2Hi >> 4) { c->status.Result = GU_COLD_WPR2_UP; return; }
    if (!GuColdAccess(c, FALSE)) { c->status.Result = GU_COLD_CANCELLED; return; }
    c->status.Flags |= GU_COLD_ENTRY_READY;
    c->status.Result = GU_COLD_READY;
}
static void GuColdRestore(struct gu_cold *c)
{
    struct gu_cold_config s;
    ULONG requested;
    BOOLEAN exact = TRUE;
    c->status.RestoreStatus = (ULONG)STATUS_DEVICE_NOT_READY;
    /* Logical cancellation does not imply power loss. Cleanup may restore
     * MSE under fresh access/config guards; removal/power loss forbid it. */
    if (!GuColdConfig(c, &s, FALSE, TRUE)) goto failed;
    if ((s.command & ~GU_PCI_COMMAND_MEMORY) != (c->status.OriginalCommand & ~GU_PCI_COMMAND_MEMORY))
        c->status.Flags |= GU_COLD_OTHER_BITS_CHANGED;
    requested = (s.command & ~GU_PCI_COMMAND_MEMORY) | (c->status.OriginalCommand & GU_PCI_COMMAND_MEMORY);
    if (requested != s.command) {
        c->status.RestoreStatus = (ULONG)GuColdCommand(c, (u16)requested, &c->status.RestoreBytes,
            GU_COLD_RESTORE_ATTEMPTED, TRUE);
        exact = c->status.RestoreStatus == (ULONG)STATUS_SUCCESS && c->status.RestoreBytes == sizeof(u16);
    } else c->status.RestoreStatus = (ULONG)STATUS_SUCCESS;
    if (!GuColdConfig(c, &s, FALSE, TRUE)) goto failed;
    c->status.RestoredCommand = s.command;
    if (!exact || s.command != requested) { c->status.RestoreStatus = (ULONG)STATUS_DATA_ERROR; goto failed; }
    c->status.Flags |= GU_COLD_RESTORE_VERIFIED;
    if (c->status.Flags & GU_COLD_OTHER_BITS_CHANGED) c->status.Result = GU_COLD_COMMAND_CHANGED;
    return;
failed:
    c->status.Result = GU_COLD_RESTORE_FAILED;
}
void GuColdRun(struct gu_cold *c, GU_COLD_CHECKPOINT checkpoint, void *context)
{
    struct gu_cold_config s;
    if (c->attempted) return;
    c->attempted = TRUE;
    c->status.Flags |= GU_COLD_STARTED;
    if (c->prepares != 1) { c->status.Result = GU_COLD_SKIPPED; goto finish; }
    c->status.Result = GU_COLD_CONFIG_FAILED;
    if (!GuColdConfig(c, &s, FALSE, FALSE)) goto finish;
    c->status.OriginalCommand = s.command;
    c->status.Flags |= GU_COLD_ORIGINAL_VALID;
    c->status.JournalStatus = (ULONG)(checkpoint ? checkpoint(context, &c->status) : STATUS_NOT_SUPPORTED);
    if (c->status.JournalStatus != (ULONG)STATUS_SUCCESS) { c->status.Result = GU_COLD_JOURNAL_FAILED; goto finish; }
    /* Recheck after persistence; no saved snapshot is an atomic PCI span. */
    if (!GuColdConfig(c, &s, FALSE, FALSE) || s.command != c->status.OriginalCommand) goto finish;
    if (!(s.command & GU_PCI_COMMAND_MEMORY))
        c->status.EnableStatus = (ULONG)GuColdCommand(c, (u16)(s.command | GU_PCI_COMMAND_MEMORY),
            &c->status.EnableBytes, GU_COLD_ENABLE_ATTEMPTED, FALSE);
    else c->status.EnableStatus = (ULONG)STATUS_SUCCESS;
    c->status.Result = GU_COLD_ENABLE_FAILED;
    if (GuColdConfig(c, &s, TRUE, FALSE)) {
        c->status.EnabledCommand = s.command;
        if (s.command == (c->status.OriginalCommand | GU_PCI_COMMAND_MEMORY) &&
            c->status.EnableStatus == (ULONG)STATUS_SUCCESS) {
            c->status.Flags |= GU_COLD_ENABLE_VERIFIED;
            GuColdEntry(c);
        }
    }
    /* Only a ready entry, and only the decode this span opened. The hook
     * returns before the restore below, which closes the span as it does for
     * the admission-only probe. */
    if (c->engine && c->status.Result == GU_COLD_READY) {
        c->status.Flags |= GU_COLD_ENGINE_RAN;
        (void)c->engine(c->engine_context, c);
    }
    /* Cleanup even a short enable: it may have changed MSE. Verify unchanged
     * original-enabled state too, without claiming ownership of that bit. */
    GuColdRestore(c);
    if ((c->cancelled || c->removed) && c->status.Result != GU_COLD_RESTORE_FAILED &&
        c->status.Result != GU_COLD_COMMAND_CHANGED) c->status.Result = GU_COLD_CANCELLED;
finish:
    c->status.Flags |= GU_COLD_FINISHED;
    if (checkpoint) {
        NTSTATUS final_status = checkpoint(context, &c->status);
        if (final_status != STATUS_SUCCESS) {
            c->status.JournalStatus = (ULONG)final_status;
            c->status.Result = GU_COLD_JOURNAL_FAILED;
        }
    }
}
