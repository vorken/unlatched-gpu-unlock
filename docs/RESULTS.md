<!-- Modified for Unlatched, 2026-11-28: retain historical measurements and record final r5 release scope. -->
<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Windows results

This page retains the Windows-driver measurements. See [UEFI results](../uefi/docs/RESULTS.md) and [the unresolved overnight incident](../uefi/docs/KNOWN-ISSUES.md) for the separate preboot path.

For the exact tested AMD/NVIDIA hybrid MUX, current hibernation/sleep/Fast
Startup conditions and historical preboot interface/DMA limitation, see
[TESTED-CONDITIONS.md](TESTED-CONDITIONS.md). These observations do not add
a sleep/resume, full-shutdown or new UEFI unlock test.

On 27 November 2026, 0.10.8 r3 with operatorfix1 completed two consecutive automatic
boots and monitor renewals on one XMG CORE 15 / TongFang GM5ZN8W. The GPU was an
RTX 3080 Laptop GA104 (10de:249c, subsystem 11141d05, revision A1), on Windows
11 26200 with NVIDIA 617.42 and VBS/HVCI enabled. These measurements support
that configuration; they do not establish support for other devices.

## MMA throughput

The same pinned native sm_86 executable, GPU, driver, random seed and
1-second x 3-repeat protocol were used for stock and r3. Stock was measured
after an unarmed restart. r3 was checked both before and after UltraBERT.

| Operation | Stock TFLOPS | r3 before UltraBERT | r3 after UltraBERT |
| --- | ---: | ---: | ---: |
| FP16 inputs, FP32 accumulation | 42.3 | 84.2 | 84.0 |
| BF16 inputs, FP32 accumulation | 42.3 | 84.2 | 84.0 |
| TF32 | 21.1 | 42.0 | 42.0 |
| FP16 inputs, FP16 accumulation (control) | 84.2 | 84.9 | 84.0 |
| FP32 FMA (control) | 19.2 | 19.1 | 18.8 |
| FP64 FMA (control) | 0.3 | 0.3 | 0.3 |

FP32-accumulating tensor throughput was about 1.99x stock. The controls do not
show that doubling. This agrees with the earlier 0.10.7 capture, which first
showed the unlock. Attribution: [KohakuBlueleaf/mmapeak](https://github.com/KohakuBlueleaf/mmapeak)
at `cb43e95423be799eeb038cce0dfca1ba1c5572a8`, derived from
[ReinForce-II/mmapeak](https://github.com/ReinForce-II/mmapeak). The benchmark
source/binary is not redistributed here; its measured executable hash is in
the [sanitized data](evidence/measurements-20261127.json).

## Selected UltraBERT student

A privately trained Haiku-supervised student based on
[dmis-lab/UltraBERT-150M](https://huggingface.co/dmis-lab/UltraBERT-150M) used the
same selected epoch-5 checkpoint, four tokenized filing inputs, package
versions and timing code in both boots. Parameters were FP32, inference used
BF16 autocast and FlashAttention 2, and compilation was off. Each row is the
median of three timing-pass medians; each pass contains five timed samples
after warm-up. Checkpoint loading, tokenization and filing I/O are outside
these timings.

| Batch x tokens per filing | Stock tokens/s | r3 tokens/s | Observed gain |
| --- | ---: | ---: | ---: |
| 1 x 2,048 | 39,376 | 39,400 | No clear gain |
| 4 x 2,048 | 55,414 | 66,316 | +19.7% |
| 1 x 8,192 | 43,775 | 54,291 | +24.0% |
| 1 x 16,384 | 36,507 | 47,656 | +30.5% |
| 1 x 32,768 | 26,741 | 36,760 | +37.5% |

Single-filing 2K inference was essentially unchanged (+0.06% median, with
overlapping pass ranges). Batching and longer contexts improved by about
20–37%. A 2x peak MMA result therefore did not produce a 2x model result.
Four saved full-window prediction scores matched exactly, outputs were finite
and repeat checks passed, and the checkpoint/source hashes stayed unchanged.
This checks a small set of outputs; it is not a general accuracy guarantee.

Stock and r3 were measured the same day in separate boots. Clocks and power
were observed rather than locked; this is not a repeated interleaved A-B-A
study. Whole-run UltraBERT telemetry peaked at 87 C stock and 86 C r3 around
the 140 W limit, without sampled thermal-slowdown flags. These short tests do
not establish long-duration stability. The private checkpoint and filing
inputs are not distributed, so this application timing is an observation of
that private model/workload, not a publicly reproducible model benchmark.

## Boot persistence evidence

Two consecutive automatic r3 boots consumed their strict tickets durably at Fill
using the registry flush; the marker fallback was not needed in either boot. The engine returned zero,
the selector record showed the unlocked values, MSI replay verified and NVIDIA
started with problem 0. The operator reported normal displays. The monitor
acknowledged each boot and minted a distinct future ticket after each. That future ticket
and automatic state remained unchanged during the MMA/model measurements.

These are historical r3 observations. r5 evidence and current publication
status are recorded separately below and in PUBLICATION-READINESS.md. Two
normal boots are not evidence that every reboot/power scenario is covered.

The [machine-readable summary](evidence/measurements-20261127.json) excludes
computer/user names, GPU UUIDs, private paths, ticket identities, documents and
token data. Raw logs are retained privately; hashes bind this summary to those
reviewed records without redistributing kernel binaries, dumps or firmware.

## Second automatic boot follow-up

The next normal restart consumed the first boot's renewed ticket, advanced the
startup sequence and produced another paired acknowledgment and new ticket.
The consumed ticket was about 42 minutes old; automatic next-boot tickets use
the shutdown/boot policy rather than the manual one-shot 300-second deadline.
Pinned MMA measured 84.2 TFLOPS FP16-to-FP32, 84.1 BF16-to-FP32 and 42.0 TF32
again, with NVIDIA problem 0 and future-ticket state unchanged. UltraBERT was
not rerun on the second boot; its table above belongs to the first r3 boot.

The diagnostic dword at 0x89c varied from 8 on the first r3 reset to 7 on the
second. Its role is unestablished; no write/repair is proposed. Current MSI
handoff and NVIDIA health were verified separately. The unpaired historical
teardown record is not used as evidence about either current boot.

See [sanitized boot follow-up](evidence/automatic-boots-20261127.json).

## Scope of these historical results

These measurements and the linked two-boot summary describe r3, not r5. The
later r3 SYSTEM task/ACL capture passed; its monitor had disabled itself on
diagnostic overflow. The reported display timeout was followed by another
unlocked MMA run, but no actual sleep/D3cold retention was established. The
first r5 reviewfix1 boot and measurements below are newer evidence. Manual
refill, retry/exhaustion, idle and recovery are still unproven. Current release
gates are in RELEASE-GATE.json.

## First r5 reviewfix1 automatic boot and measured performance

One normal r5 boot/renewal passed on 28 November, with durable registry token,
engine/selectors/MSI handoff and NVIDIA problem 0. Current paired raw records
passed production Test-BootProof against the consumed preboot ticket. The
healthy monitor prepared five future attempts, unchanged through all workloads.
The actual login-status window was seen; it reports boot/health proof, not rate.

| MMA mode | Saved stock TFLOPS | r5 before | r5 between runs | r5 after |
| --- | ---: | ---: | ---: | ---: |
| mma_f16f16f16_16_16_16 | 84.2 | 83.8 | 83.1 | 82.7 |
| mma_f16f16f32_16_16_16 | 42.3 | 84.2 | 83.1 | 83.2 |
| mma_bf16bf16f32_16_16_16 | 42.3 | 84.1 | 81.2 | 83.2 |
| mma_tf32tf32f32_16_16_8 | 21.1 | 41.1 | 41.5 | 41.6 |
| fma_fp32 | 19.2 | 19.1 | 18.6 | 18.8 |
| fma_fp64 | 0.3 | 0.3 | 0.3 | 0.3 |

Same epoch-5 checkpoint, four tokenized inputs, BF16/FlashAttention settings and
package versions as stock/r3. The first run had 24.6% spread at 2K and 19.1%
at 8K, so one full unchanged repeat was retained. Summary uses all six r5
passes versus three saved stock passes; no run was discarded.

| Batch x width | Stock tokens/s | r5 first median | r5 repeat median | All-six median | Gain |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1 x 2K | 39,376 | 36,591 | 38,567 | 38,450 | -2.4% |
| 4 x 2K | 55,414 | 64,180 | 65,995 | 64,973 | +17.3% |
| 1 x 8K | 43,775 | 51,009 | 54,585 | 52,518 | +20.0% |
| 1 x 16K | 36,507 | 46,053 | 47,386 | 47,185 | +29.2% |
| 1 x 32K | 26,741 | 36,263 | 36,914 | 36,312 | +35.8% |

The 1x2K case has no clear benefit; 2K/8K timing variability is retained in the
evidence. Four saved full-window scores match exactly in each run. Source and
checkpoint unchanged; NVIDIA problem 0 and fresh monitor healthy after testing.
Both runs peaked at 86 C, with no sampled thermal-slowdown flag.

This is warm inference, excluding loading/tokenization/I/O, not training or
general numerical/model accuracy. Stock was recorded 27 November, r5 on
28 November; clocks were observed, not locked, and runs were not interleaved.
No long-duration stability, full pipeline, other-GPU or power-loss retention
claim follows. See [sanitized r5 data](evidence/r5-first-boot-and-performance-20261128.json)
and [remaining release steps](PREPUBLICATION-STEPS.md).

## Second controlled normal r5 boot — 28 November

The saved future ticket from the first r5 renewal was consumed in the next
full boot. Production raw Test-BootProof accepts the unmodified startup,
engine and MSI records against the saved pre-restart state/journal. Durable
registry consumption, engine 0, selectors 88888888/8, paired MSI restore and
NVIDIA problem 0 were recorded. A matching acknowledgement renewed a different
future session with used=0/remaining=5. The supplied fresh status window shows
the monitor healthy. Two consecutive normal r5 boots/renewals are demonstrated.

No MMA or UltraBERT ran in this second-boot review, so all performance figures
above remain first-boot measurements. Current throughput is not established
by the viewer. The diagnostic config dword at 0x89c was 0x0000000c this time;
its role remains unknown and no write is proposed. Later idle/manual-refill
checks follow below; this boot alone does not validate those or recovery/
retry/full-shutdown scenarios.
See [sanitized second-boot evidence](evidence/r5-second-normal-boot-20261128.json).

## Later second-boot display-timeout check

After an operator-reported ordinary display timeout and normal return, the
pinned MMA unlocked-ratio gate passed: FP16-to-FP32 67.0, BF16-to-FP32 65.2,
TF32 32.8 TFLOPS; FP16 accumulation control 66.0 and scalar FP32 15.4.
These absolute rates are lower than the earlier 84/84/42 run, and the controls
also decreased. Cause is unestablished; do not present this as unchanged peak
performance. Active SM median was 1755 MHz, peak 83 C, no sampled thermal
slowdown. Clocks and power settings were not changed.

Fresh healthy monitor samples advanced across the workload. Production
Read-BootWatchProof accepted both saved scopes against the original boot
anchor, with 494 total events, 64 retained and 430 dropped. Complete arming,
64-byte journal and paired record bytes stayed unchanged: five future attempts,
Mode=4/enabled=1, NVIDIA problem 0. This supports ordinary display-timeout
retention only, not system sleep or GPU power loss. No UltraBERT rerun.
See [sanitized idle evidence](evidence/r5-after-display-timeout-20261128.json).

## Regular manual future-bank replacement

The operator ran the no-trigger replenishment task once on the existing enabled
session. Task Ready/result 0 and a fresh run time pair with a new future bank:
new session/first-attempt identity, max=5, used=0/remaining=5, Mode=4/enabled=1,
same armed-in boot/baseline and expected image/INF. Arm timestamp/FILETIME and
first-attempt XOR identity are consistent. last_acknowledged=null is expected
because the manual path supplies no prior acknowledgement for the new bank.

This demonstrates regular replacement of an already-full future bank, not
depleted/exhausted or disabled-session recovery, nor subsequent consumption of
this new ticket. No current GPU-rate test or independent live query was run by
the reviewer. The provided signed BootStatus validates its retry-journal fields;
no separate new binary journal was exported. Disabled resume remains untested;
the operator waived recovery/re-enrollment and full shutdown/full-boot as
publication requirements, alongside retry/exhaustion/fallback. These hardware
flags remain false, not passed. [Sanitized evidence](evidence/r5-regular-manual-refill-20261128.json).
