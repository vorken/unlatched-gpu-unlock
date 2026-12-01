<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: measured power conditions and historical UEFI interface blocker. -->
# Windows tested conditions

This page describes the historical Windows-driver test configuration, including test signing on. The separate [UEFI configuration](../uefi/README.md) used test signing off and no experimental Windows filter. Neither component's conditions or tests validate the other.

The evidence is from one XMG CORE 15 / TongFang GM5ZN8W with Ryzen 9 5900HX,
RTX 3080 Laptop GA104 and an AMD/NVIDIA hybrid MUX configuration. AMD owns the
internal panel; NVIDIA drives two external displays. Firmware MUX mode and the
AMD stack were unchanged. Windows 11 26200/NVIDIA 617.42, VBS/HVCI and IOMMU/
interrupt remapping were enabled. The tested delivery used Windows test signing
enabled and Secure Boot disabled. This source export builds unsigned packages.

## Power conditions

A read-only check on 28 November confirmed the current setup:

| Condition | Observed state |
| --- | --- |
| Hibernation | Disabled: HibernateEnabled=0, no hiberfil.sys |
| Windows Fast Startup | Unavailable/effectively off because hibernation is disabled |
| Saved Fast Startup preference | HiberbootEnabled=1 remains stored; this does not make hybrid boot active |
| Sleep after, AC and battery | Never (both timeout values 0) |
| Hibernate after, AC and battery | Never (both timeout values 0) |
| Hybrid sleep, AC and battery | Off |
| S1/S2/S3 and S0 Low Power Idle | Reported unavailable by powercfg /a on this setup |
| Wake timers, AC and battery | Disabled |
| Active power plan | High performance |
| Display timeout, AC and battery | Ten minutes; display timeout is distinct from system sleep |

The demonstrated boots therefore used a setup with hibernation and effective
Fast Startup off, not a validated hybrid-boot/resume path. The older preboot
capture also recorded firmware Fast Boot disabled; that is a separate firmware
setting and was not freshly read or changed in this review.

These conditions matter because the unlock is volatile: losing GPU power can
erase it. Disabled system sleep does not prove that device-level idle D3cold
is impossible. The ordinary display-timeout test demonstrated retained unlocked
ratios on that occasion, not survival of actual GPU power loss. No power setting
was changed to prepare this release. See [power evidence](evidence/tested-power-conditions-20261128.json).

## Why the earlier UEFI route was blocked here

The missing component was **the GPU's per-device EFI_PCI_IO_PROTOCOL interface
and its parent bridge interface**, not an absent IOMMU. In this laptop's captured
MSHybrid configuration, exact firmware analysis found a display-policy branch
that skips their publication; live public/private handle observations matched.
The GPU existed, was powered in D0 and could be read through the root bridge.
The later same-boot observation again found the missing handles consistently.

Root-bridge common-buffer Map calls succeeded, but 305 sampled IOMMU page walks
had zero effective device read/write permission bits. The native per-device
mapping path also grants access using the device's published handle. A root
mapping alone therefore did not establish GPU-authorized DMA. These diagnostic
captures did not run the unlock or prove a GPU DMA transfer; they showed why
the existing native-PCI-I/O preboot route could not be used as-is on this board.

The Windows filter avoids dependence on that missing firmware interface.
Windows enumerates the GPU and KMDF supplies owned, device-logical DMA buffers.
This is separate from the reset/MSI handoff repair that lets NVIDIA start after
the Windows-stage unlock. Windows success does not supply the missing UEFI
handle or automatically solve preboot DMA authorization.

A UEFI-only implementation could avoid loading this custom Windows driver,
but it remains a separate port requiring a valid preboot DMA path and proven
handoff/retention. Keeping Secure Boot enabled also requires a trusted EFI
execution chain. That earlier Windows release supplied no UEFI implementation
and changed no firmware/MUX setting. See [historical evidence](evidence/historical-uefi-interface-blocker.json)
and [UEFI's PCI protocol definitions](https://uefi.org/specs/UEFI/2.10/14_Protocols_PCI_Bus_Support.html).

## Later UEFI integration

The UEFI blocker discussion above describes the earlier investigation. The narrowly pinned native transport and internal route described in [UR4-r3](../uefi/README.md) passed validation on 30 November. The older evidence provides historical context; the current UEFI implementation has separate requirements and results.
