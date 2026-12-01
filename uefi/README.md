<!-- SPDX-License-Identifier: GPL-2.0-only -->
# UEFI integration: UR4-r3

I run [Zagitta's unlock engine](https://github.com/Zagitta/gpu-unlock) before
Windows, then hand off to the original Windows EFI loader. The engine and
unlock technique are Zagitta's. I reused the credited Windows engine port and
parts of [tobecsw's UEFI port](https://github.com/tobecsw/rtx3080m-unlock).
See [credits](CREDITS.md), [provenance](PROVENANCE.json) and
[my integration changes](MODIFICATIONS.md).

I tested the private exact profile on one XMG CORE 15 / TongFang GM5ZN8W,
Ryzen 9 5900HX and RTX 3080 Laptop GPU, GA104 10de:249c / subsystem 11141d05.
BIOS N.1.61A15, EC1.36, Windows 11 26200 and NVIDIA 617.42 were used.
VBS/HVCI stayed enabled; Windows test signing and Secure Boot were off.
The AMD internal panel and two external NVIDIA displays were connected.

This is experimental **source for review and adaptation**, with synthetic
storage identities. I do not include my private disk/partition identities,
firmware images, NVIDIA payloads, EFI executables or installation receipts.
The public disk-identity check deliberately refuses deployment. I have not
hardware-tested these synthetic identities or a general installer.
Building the source does not enroll a machine or enable automatic unlock.

## Current stability issue

On 1 December 2026, my UEFI-unlocked private-profile boot developed an overnight
graphics deadlock and fatal NVIDIA timeout-recovery failure (`0x116`). All
screens stayed black. The trigger and any unlocked-state contribution remain
unresolved. See [known issues and the timeline](docs/KNOWN-ISSUES.md).

## Results

On the same normal internal-SSD automatic boot, I measured FP16→FP32
84.2 TFLOPS, BF16→FP32 84.2 and TF32 42.1 after closing Chrome on an external
display. Earlier in that boot, those rates were around 67/67/34.5, with lower
scalar/control rates too. The idle GPU load and PCIe traffic fell when I closed
Chrome. That supports graphics/composition/copy contention; I did not isolate
those contributions with a reopen/close A-B-A experiment.

I also confirmed the selected UltraBERT checkpoint's four saved scores exactly
in two complete inference runs. Six-pass median warm inference gains versus
the saved stock run were approximately 18% at batch 4×2K, 21% at 8K, 29% at 16K
and 37% at 32K. Batch 1×2K was noisy and about 30% slower. Both runs reached 87°C
and included sampled thermal slowdown. I make no training-speed, complete
filing-pipeline, general-accuracy or long-duration stability claim.
See [results and complete ranges](docs/RESULTS.md).

## Boot and DMA design

My dispatcher has no GPU/MMIO/DMA operations. For attempts 1–6 it queues the
next BootNext before loading the unlock application. Attempt 7 queues no retry,
leaving the normal Windows-first boot order as the fallback. The application
spends a durable attempt before GPU work. After at least 180 seconds of healthy
Windows plus matching current-boot engine/cleanup proof, the monitor queues
the future route before renewing seven attempts. Foreign BootNext overrides
are preserved. Windows Recovery remains enabled.

My machine's hybrid firmware does not expose the needed endpoint PCI I/O
interface. I added the narrowly pinned root-bridge/IOMMU transport, checked
ownership and mapping proofs. **Every DMA mapping must stay below 512 pages:**
at most 511 pages per mapping; the tested run used 49 pieces. I retained the
engine's selector, one-FLR, cleanup and Windows-handoff checks.

The exact A15 executable comparisons remain mandatory. I verified that A17
changes those comparisons and is rejected. This source does not support an
A17 upgrade, another board, another storage layout or a different driver by
removing a guard. See [build and profile requirements](docs/BUILD.md).

## Evidence limits

I demonstrated a normal boot without USB/F7, connected displays, current
engine/cleanup/handoff proof, one retry admission and healthy seven-attempt
renewal. I have not demonstrated all-seven exhaustion, repeated long-term
cycles, sleep/D3cold persistence, general recovery or long workloads. The
protected SYSTEM captures bind the boot proof; I did not independently verify
the latest SSD log's exact on-media durability. These are separate from MMA.

The Windows driver remains a separate, previously published path. Its
publication waivers do not count as UEFI tests. See [source release status](RELEASE-GATE.json).
