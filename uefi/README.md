<!-- SPDX-License-Identifier: GPL-2.0-only -->
# UEFI integration: UR4-r3

The native UEFI application runs [Zagitta's unlock engine](https://github.com/Zagitta/gpu-unlock)
before Windows, then transfers control to the original Windows EFI loader. The engine
and unlock technique are Zagitta's. The implementation reuses the credited
Windows engine port and parts of [tobecsw's UEFI port](https://github.com/tobecsw/rtx3080m-unlock).
See [credits](CREDITS.md), [provenance](PROVENANCE.json) and
[integration changes](MODIFICATIONS.md).

I tested the private exact profile on one XMG Neo 15 e21 / TongFang GM5ZN8W,
Ryzen 9 5900HX and RTX 3080 Laptop GPU, GA104 10de:249c / subsystem 11141d05.
BIOS N.1.61A15, EC1.36, Windows 11 26200 and NVIDIA 617.42 were used.
VBS/HVCI stayed enabled; Windows test signing and Secure Boot were off.
The AMD internal panel and two external NVIDIA displays were connected.

This is experimental **source for review and adaptation**, with synthetic
storage identities. Private disk/partition identities, firmware images, NVIDIA
payloads, EFI executables and installation receipts are excluded. The public
disk-identity check deliberately refuses deployment. These synthetic identities
and a general installer have not been hardware-tested.
Building the source does not enroll a machine or enable automatic unlock.

The tested hybrid route retains the AMD internal-panel path and NVIDIA external
display paths without switching to dGPU-only mode. The missing firmware interface
was the GPU's per-device PCI I/O protocol; the IOMMU itself remained active.
See the [technical walkthrough](docs/TECHNICAL.md) for root-bridge access, owned
DMA mappings, IOMMU permissions, the engine and handoff. The [boot-layout guide](docs/BOOT-LAYOUT.md)
documents the real tested partition geometry and paths; only unique identifiers
were substituted in the public reference profile.

For a fork or coding assistant, [INTEGRATION-MAP.json](INTEGRATION-MAP.json)
maps the implementation to exact files/symbols, attachment points, local inputs,
build steps and diagnostic checks. Follow the [AI workflow](docs/AI-WORKFLOW.md)
to inspect or adapt a profile without treating a source build as enrollment.

## Current stability issue

On 1 December 2026, the UEFI-unlocked private-profile boot developed an overnight
graphics deadlock and fatal NVIDIA timeout-recovery failure (`0x116`). All
screens stayed black. The trigger and any unlocked-state contribution remain
unresolved. See [known issues and the timeline](docs/KNOWN-ISSUES.md).

## Results

On the same normal internal-SSD automatic boot, I measured FP16→FP32
84.2 TFLOPS, BF16→FP32 84.2 and TF32 42.1 after closing Chrome on an external
display. Earlier in that boot, those rates were around 67/67/34.5, with lower
scalar/control rates too. Idle GPU load and PCIe traffic fell after Chrome
closed. That supports graphics/composition/copy contention; no reopen/close
A-B-A experiment was performed to isolate those contributions.

I also confirmed the selected UltraBERT checkpoint's four saved scores exactly
in two complete inference runs. Six-pass median warm inference gains versus
the saved stock run were approximately 18% at batch 4×2K, 21% at 8K, 29% at 16K
and 37% at 32K. Batch 1×2K was noisy and about 30% slower. Both runs reached 87°C
and included sampled thermal slowdown. Training speed, complete filing-pipeline
throughput, general accuracy and long-duration stability remain unestablished.
See [results and complete ranges](docs/RESULTS.md).

## Boot and DMA design

The dispatcher has no GPU/MMIO/DMA operations. For attempts 1–6 it queues the
next BootNext before loading the unlock application. Attempt 7 queues no retry,
leaving the normal Windows-first boot order as the fallback. The application
spends a durable attempt before GPU work. After at least 180 seconds of healthy
Windows plus matching current-boot engine/cleanup proof, the monitor queues
the future route before renewing seven attempts. Foreign BootNext overrides
are preserved. Windows Recovery remains enabled.

The tested machine's hybrid firmware does not expose the needed endpoint PCI
I/O interface. The narrowly pinned root-bridge/IOMMU transport provides checked
ownership and mapping proofs. **Every DMA mapping must stay below 512 pages:**
at most 511 pages per mapping; the tested run used 49 pieces. The engine's
selector, one-FLR, cleanup and Windows-handoff checks are retained.

The exact A15 executable comparisons remain mandatory. A17 changes the
compared code and is rejected by the gate. This source does not support an
A17 upgrade, another board, another storage layout or a different driver by
removing a guard. See [build and profile requirements](docs/BUILD.md).

## Evidence limits

Recorded tests demonstrate normal boot without USB/F7, connected displays,
current engine/cleanup/handoff proof, one retry admission and healthy
seven-attempt renewal. All-seven exhaustion, repeated long-term cycles,
sleep/D3cold persistence, general recovery and long workloads remain unproven.
Protected SYSTEM captures bind the boot proof; the latest SSD log's exact
on-media durability was not independently verified. These are separate from MMA.

The Windows driver remains a separate, previously published path. Its
publication waivers do not count as UEFI tests. See [source release status](RELEASE-GATE.json).
