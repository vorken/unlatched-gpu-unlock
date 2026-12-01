<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Windows r5 reviewfix1 + UEFI UR4-r3 — experimental source update

1 December 2026

The native UEFI integration is included alongside the existing Windows KMDF
path in `vorken/unlatched-gpu-unlock`. The project overview covers both components,
with [Windows](windows/README.md) and
[UEFI](uefi/README.md) landing pages. Driver, engine, native transport, controller
and build algorithms remain unchanged from the reviewed source snapshot.

**The engine and unlock technique are Zagitta's.** Windows-port, UEFI-base and
TianoCore credits and original notices are retained. Project-specific integration
work is documented separately. See [credits](CREDITS.md) and
[provenance](PROVENANCE.json).

## UEFI reference source

UR4-r3 includes the narrowly pinned native root-bridge/IOMMU transport,
below-512-page mappings (511 maximum), current-boot proof, seven-attempt bank,
BootNext dispatcher and protected Windows healthy acknowledgement. Recorded
tests show normal internal boot without USB/F7, connected external displays,
one retry admission, engine/cleanup success and renewal. The public profile is
synthetic and deliberately not enrolled; a general installer is not hardware-tested.

Short UEFI MMA measured 84.2/84.2/42.1 TFLOPS for FP16→FP32/BF16→FP32/TF32.
Two selected UltraBERT inference runs reproduced larger-context gains and four
saved scores exactly per run. Results include the noisy 1 × 2K regression, lower
post-load rates, 87°C peaks and thermal flags. See [UEFI results](uefi/docs/RESULTS.md).

## Known overnight failure

On 1 December, an unlocked private-profile boot developed a graphics deadlock,
then an NVIDIA engine timeout and fatal `0x116 VIDEO_TDR_FAILURE` after about
10 hours 36 minutes. All screens stayed black. The trigger and any contribution
from the unlocked state remain unresolved. The next boot's EFI proof/healthy
renewal passed; that does not establish a fix. The failure is documented in
[known issues](uefi/docs/KNOWN-ISSUES.md) and sanitized evidence, with no raw dumps.

All-seven exhaustion, many consecutive cycles, general recovery, GPU power-loss
persistence and broad accuracy remain unproven. Windows publication waivers
do not count as UEFI passes or waive this observed failure.

## Windows component and distribution

The Windows component remains 0.10.8 r5 reviewfix1. Its two normal boot/renewal
results, bounded five-attempt policy, numerical/performance evidence and explicit
untested limitations remain separately documented in the
[Windows release notes](windows/RELEASE-NOTES.md).

This update distributes source and reviewed small test fixtures only. EFI/SYS
payloads, firmware, private deployment identities, keys, raw dumps, weights and
datasets are excluded. The exact BIOS comparison arrays are generated locally.
The existing A15 gate rejects A17; no A17 firmware adaptation is included.
