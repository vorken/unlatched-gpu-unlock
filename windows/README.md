<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: Windows component landing page; runtime code unchanged. -->
# Windows KMDF integration — r5 reviewfix1

[Project overview](../README.md) · [Separate UEFI path](../uefi/README.md)

This page covers the Windows driver and its November 2026 evidence. The later UEFI overnight failure is documented separately in [known issues](../uefi/docs/KNOWN-ISSUES.md). Each component requires its own validation.

Run [Zagitta's GPU unlock](https://github.com/Zagitta/gpu-unlock) at boot on
Windows, before NVIDIA initializes the GPU. **The unlock engine and technique
are Zagitta's.** This project supplies the Windows KMDF filter, framework DMA
ownership, reset/MSI handoff, diagnostics and controller tools. See
[credits](../CREDITS.md) and [source provenance](../PROVENANCE.json).

**0.10.8 r5 reviewfix1 — experimental source release.** Tested on one XMG CORE
15 / TongFang GM5ZN8W with an RTX 3080 Laptop GPU (GA104, 10de:249c, subsystem
11141d05, revision A1), Ryzen 9 5900HX, Windows 11 26200 and NVIDIA 617.42.
This is an AMD/NVIDIA hybrid MUX system: AMD drives the internal panel, NVIDIA
drives two external displays. Firmware MUX mode and the AMD stack were unchanged.
The driver retains this narrow device/bus allowlist; other configurations
are unsupported by the evidence.

The tested machine used VBS/HVCI enabled, Windows test signing enabled and
Secure Boot disabled. This source release builds **unsigned** packages;
deployment requires a separately reviewed, locally signed delivery.
That driver does not remove Windows signing requirements. The separate
[UEFI path](../uefi/README.md) does not load this Windows filter.

Tested with hibernation disabled, no available system standby states and sleep/
hibernate timers set to Never. Windows Fast Startup is effectively off because
hibernation is disabled, although its saved preference remains on. Display
timeout is ten minutes. See [exact tested conditions and the earlier UEFI
interface/DMA blocker](../docs/TESTED-CONDITIONS.md).

## What it achieves

The unlock removes the observed tensor rate cap in FP16/BF16 with FP32
accumulation and in TF32. I measured the following short MMA rates on the first r5 boot:

| Operation | Stock | r5 unlocked |
| --- | ---: | ---: |
| FP16 inputs, FP32 accumulation | 42.3 TFLOPS | 83.2–84.2 TFLOPS |
| BF16 inputs, FP32 accumulation | 42.3 TFLOPS | 83.2–84.1 TFLOPS |
| TF32 | 21.1 TFLOPS | 41.1–41.6 TFLOPS |

Controls did not show that doubling. I also tested matched warm inference with
a selected Haiku-supervised UltraBERT-150M student:

| Batch x context | Stock tokens/s | r5 tokens/s | Gain |
| --- | ---: | ---: | ---: |
| 1 x 2K | 39,376 | 38,450 | -2.4%; no clear gain |
| 4 x 2K | 55,414 | 64,973 | +17.3% |
| 1 x 8K | 43,775 | 52,518 | +20.0% |
| 1 x 16K | 36,507 | 47,185 | +29.2% |
| 1 x 32K | 26,741 | 36,312 | +35.8% |

r5 figures use all six timing passes across two complete runs; three saved
stock passes form the comparison. The first r5 run had timing noise at 2K/8K;
both runs and their ranges are retained. Same checkpoint, inputs, BF16/
FlashAttention settings and versions; four saved full-window scores match
exactly in each run. Stock and r5 were measured on different days, with clocks
observed rather than locked. Peak r5 temperature was 86 C, without a sampled
thermal-slowdown flag. Weights and private inputs are not redistributed.
**The 32K gain is inference, not training or complete filing-pipeline speed.**
See [all measurements and limitations](../docs/RESULTS.md).

## Automatic arming

r5 retains the proven engine, DMA, cold Fill, reset and MSI handoff. It uses a
durable bank of **five eligible attempt boots total**: first attempt plus four
retries. The first Fill spends one durably before GPU access. A verified healthy
boot renews five future attempts after the health window. A crash before Fill
spends no GPU attempt. Explicit failure or exhaustion disables automatic mode.

A protected SYSTEM task with no triggers permits an Administrator to refill
future attempts manually after validation. It does not run the engine in the
current boot. The optional user status window appears three minutes after
login and reports accepted boot proof and sampled NVIDIA/monitor health;
it does not measure current tensor throughput.

Two consecutive normal r5 boot/renewal cycles passed. The real login window,
SYSTEM task identities/security, the protected payload hash/ACL traversal and a
regular enabled-session manual refill were checked. After ordinary display
timeout, MMA retained unlocked ratios and monitoring remained healthy through
430 dropped diagnostic events. Absolute rates and controls were lower in that
later run (67.0/65.2/32.8 TFLOPS); the cause is unestablished.

**Hardware scenarios left untested:** login-restart retry/exhaustion/fallback,
disabled-session recovery/re-enrollment and full shutdown/power-on behavior.
These limitations were accepted for this experimental source release;
they are recorded as publication waivers, never test passes. Sleep, hibernation
or D3cold can erase the unlock. No long-duration, broad accuracy, other-GPU or
GPU-power-loss persistence claim is made. Native safety guards remain intact.
See [readiness](../docs/PUBLICATION-READINESS.md), [boot policy](../docs/BOOT-POLICY-REVIEW.md),
[operations](../docs/OPERATIONS.md) and [recovery](../docs/RECOVERY.md).

## Offline build

```powershell
Set-Location -LiteralPath 'C:\src\unlatched-gpu-unlock'
python -B .\tools\verify.py --clang 'C:\toolchains\llvm-mingw\bin\clang.exe' --wdk-root 'C:\toolchains\wdk' --output .\build\validation
```

The verifier runs native tests, mocked controller/policy/recovery checks,
regression variants, two WDK analysis builds, INF validation and unsigned
package checks. It performs no signing, installation, task registration, GPU
test, power-setting change or reboot. See [prerequisites](../docs/BUILD.md).

No NVIDIA firmware/packages, signed drivers/catalogs, certificates/keys,
symbols, model weights, filing data or raw private captures are included.
Seven exact small driver-record fixtures support offline tests.
[Local firmware preparation](../docs/BUILD.md) uses pinned upstream inputs;
see [distribution scope](../firmware/NOTICE.md). The retired Windows user-mode
tool is omitted; shared compatibility headers and simulator remain for tests.

Maintained by [vorken](https://github.com/vorken) and Unlatched contributors.
Use [repository issues](https://github.com/vorken/unlatched-gpu-unlock/issues)
for non-sensitive reports and [SECURITY.md](../SECURITY.md) for security reporting.
The combined work is GPL-2.0-only; original notices and component MIT notices
are retained. No warranty. NVIDIA and Microsoft do not endorse the project.
