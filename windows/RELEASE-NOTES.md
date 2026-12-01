<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: experimental source release and explicit publication waivers. -->
# 0.10.8 r5 reviewfix1 — experimental Windows source release

Zagitta's tensor-rate unlock now runs in a Windows KMDF lower filter before
NVIDIA starts. The Windows integration keeps DMA buffers framework-owned and
restores guarded same-start MSI configuration after function-level reset.
The engine, DMA path, cold Fill and reset/MSI handoff retain the proven path.

r5 adds a durably counted bank of five eligible attempt boots, spent at the
original Fill before GPU access. Healthy confirmed boots replenish five future
attempts. A protected no-trigger SYSTEM task permits explicit manual refill;
the monitor retains accepted proof across diagnostic overflow and rejects a
matching release. An optional least-privilege status window appears three
minutes after login and reports boot proof/sampled health, not current rate.

On the documented RTX 3080 Laptop/AMD hybrid MUX system, two consecutive normal
r5 boots and renewals passed. First-boot MMA measured about 83–84 TFLOPS for
FP16/BF16-to-FP32 versus 42.3 stock, and about 41 TFLOPS TF32 versus 21.1.
Selected UltraBERT warm inference improved +17.3% at 4x2K, +20.0% at 1x8K,
+29.2% at 1x16K and +35.8% at 1x32K; 1x2K showed no clear gain. Both complete
runs are retained; four saved scores match exactly in each. No training gain
is claimed. See [results and protocol limits](../docs/RESULTS.md).

Ordinary display timeout retained unlocked MMA ratios and healthy monitoring
through 430 dropped diagnostic entries. Later absolute rates and controls were
lower; the cause is unknown. Regular manual replacement of an already-full,
enabled future bank passed. SYSTEM task/security and actual login-window
checks distinguish captured evidence from reported observations.

**Untested** retry/exhaustion/fallback, disabled-session recovery/re-enrollment
and full shutdown/full-boot behavior were accepted as limitations of this
experimental source release. These are publication waivers, not test passes. Native safety
guards and recovery instructions remain intact. Sleep/hibernation/D3cold can
erase the unlock. No broad hardware, general accuracy, long-duration stability
or complete application-pipeline claim is made.

This is source only and builds unsigned local packages. The tested delivery
used test signing enabled and Secure Boot disabled; this release neither
removes those Windows signing requirements nor includes the separate UEFI implementation described in the project overview.
The tested setup has hibernation disabled, system standby unavailable and
sleep/hibernate timers set to Never. Fast Startup is unavailable because
hibernation is disabled; its stored preference remains on. Display timeout is
ten minutes. Earlier UEFI attempts lacked the firmware GPU/bridge PCI I/O
interfaces and a demonstrated device-authorized DMA path, not an IOMMU itself.
See [tested conditions](../docs/TESTED-CONDITIONS.md).

No firmware, NVIDIA packages, signed binaries, keys/certificates, symbols,
private raw captures, weights or datasets are distributed.
Zagitta leads [credits](../CREDITS.md); inherited licences/notices are preserved.
