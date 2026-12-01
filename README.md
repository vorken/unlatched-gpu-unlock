<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: combined Windows/UEFI overview and current stability disclosure. -->
# Unlatched GPU Unlock — Windows and UEFI

This repository provides Windows KMDF and native UEFI integrations of
[Zagitta's NVIDIA tensor-rate unlock](https://github.com/Zagitta/gpu-unlock).
**The unlock engine and technique are Zagitta's.** The integration, transport,
boot/recovery tooling and validation are described in
[credits](CREDITS.md) and [provenance](PROVENANCE.json).

**Experimental source, tested on one laptop.** I measured the intended tensor-rate
increase; general compatibility and reliable long-term operation remain
unestablished. On 1 December 2026, the UEFI-unlocked test boot suffered an overnight
graphics deadlock and failed NVIDIA timeout recovery (`0x116`). The trigger is
unresolved. See the [incident and other UEFI limits](uefi/docs/KNOWN-ISSUES.md).

## Choose a path

| Component | Integration point | Tested configuration | Start here |
| --- | --- | --- | --- |
| Windows — 0.10.8 r5 reviewfix1 | KMDF lower filter before NVIDIA initialization | Locally test-signed driver; Windows test signing on; Secure Boot off | [Windows source, build and recovery](windows/README.md) |
| UEFI — UR4-r3 | Native EFI unlock before handing off to the original Windows loader | No experimental Windows filter; test signing off; Secure Boot off; exact A15 firmware/storage profile | [UEFI source, profile and build](uefi/README.md) |

These are alternative boot paths. The UEFI readiness checks require the
experimental Windows filter to be absent. The published UEFI controller has
synthetic storage identities and deliberately refuses live deployment; it is
reference source for review and adaptation, not a general installer.

Both paths were tested on an XMG Neo 15 e21 / TongFang GM5ZN8W with a Ryzen 9 5900HX,
RTX 3080 Laptop GPU (GA104, `10de:249c`, subsystem `11141d05`), Windows 11 26200
and NVIDIA 617.42. The AMD iGPU drives the internal panel; NVIDIA drives the
external displays. VBS/HVCI remained enabled. Other machines and firmware
versions need their own review and evidence. The UEFI A15 comparisons reject A17.

The tested UEFI route preserves both the AMD internal-panel path and NVIDIA
external-display paths without forcing dGPU-only mode. Its root-bridge/IOMMU
transport addresses the missing endpoint PCI-I/O interface while retaining DMA
permission checks. See [how the UEFI integration works](uefi/docs/TECHNICAL.md)
and the [tested internal boot layout](uefi/docs/BOOT-LAYOUT.md).

## Measured results and limits

The unlock removes the observed rate cap for FP16/BF16 inputs with FP32
accumulation and for TF32. These short matched-benchmark results are separately
scoped to each component:

| Operation | Saved stock | Windows r5 | UEFI UR4-r3 |
| --- | ---: | ---: | ---: |
| FP16 → FP32 | 42.3 TFLOPS | 83.2–84.2 TFLOPS | 84.2 TFLOPS |
| BF16 → FP32 | 42.3 TFLOPS | 83.2–84.1 TFLOPS | 84.2 TFLOPS |
| TF32 | 21.1 TFLOPS | 41.1–41.6 TFLOPS | 42.1 TFLOPS |

Clocks were observed, not locked. Background display activity affected absolute
rates; the UEFI full-rate capture followed closing Chrome on an external display.
After inference, UEFI rates were lower but retained the unlocked pattern. These
figures do not establish sustained performance or stability.

For a selected UltraBERT checkpoint, larger batches/contexts improved warm
inference by about 17–36% on Windows r5 and 18–37% on UEFI. The latest UEFI
1 × 2K case was noisy and **29.6% slower** than the saved stock run. Both UEFI
inference runs reached 87°C with sampled thermal slowdown. Four saved full-window
scores matched exactly per run; that does not establish general model accuracy.
Training speed and complete filing-pipeline throughput were not measured.

See [Windows results](docs/RESULTS.md), [UEFI results](uefi/docs/RESULTS.md),
and [current known issues](uefi/docs/KNOWN-ISSUES.md) for complete conditions,
ranges and limitations. Earlier Windows publication waivers are not UEFI tests.

## Repository layout

- [`windows/`](windows/README.md): KMDF driver, controller, decoders and Windows landing page.
- [`uefi/`](uefi/README.md): EFI source, native transport, dispatcher, reference controller and UEFI evidence.
- [`kernel/`](kernel): the credited engine and the existing Windows build inputs.
- [`docs/`](docs/README.md): documentation index, Windows procedures and historical evidence.
- [`tests/`](tests) and [`tools/`](tools): host models, source checks, packaging and asset preparation.
- [`firmware/`](firmware/NOTICE.md): local preparation tools and asset provenance; no firmware payloads.

The existing source/build paths are retained so the Windows build and tests
keep their reviewed inputs. The two landing pages explain their own build and
deployment constraints. Building this source does not install or enroll either path.

For AI-assisted diagnosis, adaptation and builds, start with the repository
[AGENTS.md](AGENTS.md), the [UEFI source map](uefi/INTEGRATION-MAP.json) and
[diagnosis/build workflow](uefi/docs/AI-WORKFLOW.md). The map identifies exact
files, symbols, profile dependencies and checks; it is not live hardware proof.

## Credits, distribution and reporting

The integrations reuse the credited Windows engine port, UEFI compatibility/I/O
base and TianoCore headers. Their upstream lineage is documented separately from
the project-specific native transport, DMA ownership, boot routing, bounded
attempt policy and validation work. See [project credits](CREDITS.md),
[UEFI credits](uefi/CREDITS.md) and the preserved component notices.

This source package includes no NVIDIA/BIOS firmware, EFI or SYS executables,
signed deliveries, certificates/keys, symbols, model weights, datasets or raw
private dumps. The UEFI BIOS comparison arrays are generated locally from exact
pinned inputs. Seven existing small Windows record fixtures and sanitized UEFI
test data support host checks. Private deployment identities are excluded.

The project uses GPL-2.0-only with applicable inherited MIT and BSD notices
preserved. Maintained by [vorken](https://github.com/vorken) and Unlatched
contributors. Use [issues](https://github.com/vorken/unlatched-gpu-unlock/issues)
for non-sensitive reports and [SECURITY.md](SECURITY.md) for private-reporting
guidance. NVIDIA and Microsoft do not endorse this project.
