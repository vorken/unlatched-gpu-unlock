<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Results: 30 November 2026

I tested the private original profile on the machine and conditions in the README.
Both complete inference runs are retained, with all six passes used per case.

| Batch × context | Saved stock tokens/s | UEFI six-pass median | Gain | UEFI six-pass range |
| --- | ---: | ---: | ---: | ---: |
| 1 × 2048 | 39,376 | 27,708 | -29.6% | 21,838–33,550 |
| 4 × 2048 | 55,414 | 65,604 | +18.4% | 65,160–66,302 |
| 1 × 8192 | 43,775 | 52,899 | +20.8% | 52,674–53,870 |
| 1 × 16384 | 36,507 | 47,220 | +29.3% | 46,975–47,851 |
| 1 × 32768 | 26,741 | 36,638 | +37.0% | 35,887–37,079 |

I confirmed four saved full-window epoch-5 scores exactly in each run. The checkpoint, source, four tokenized inputs, package versions and BF16/FlashAttention settings match the saved stock comparison. Weights remained unchanged; no training was performed.

The 1 × 2K case was noisy and regressed about 30%; it showed no gain. Its cause is not isolated. Both inference runs reached 87°C and included sampled thermal slowdown on the 140 W ceiling. These results do not show that cooling is irrelevant.

Before inference, I measured 84.2/84.2/42.1 TFLOPS in FP16→FP32/BF16→FP32/TF32 after closing Chrome on an external display. After the two inference runs, those modes measured 83.5/82.5/40.3 and 83.5/82.8/40.3. Both retained the unlocked pattern. The FP16-accumulation control was 84.2 after each run. Clocks were observed, not locked.

Earlier same-boot rates around 67/67/34.5 recovered without a new unlock, reset, clock or power-setting change. The matching fall in scalar/control throughput and drop in idle GPU/PCIe activity support graphics/composition/copy sharing. No timed reopen/close A-B-A comparison was performed.

Stock and unlocked measurements were on different dates. Measurements cover warm inference; training speed and complete filing-pipeline throughput were not measured. Four score checks do not establish general accuracy; these short runs do not establish long stability or sleep/D3cold persistence.

See the sanitized [performance evidence](evidence/performance-20261130.json) and [boot/profile evidence](evidence/boot-and-profile-20261130.json). Private weights, texts, document identifiers, token arrays, UUIDs and raw installation receipts are excluded.

## Later stability incident

An overnight graphics deadlock and fatal NVIDIA TDR were recorded on the private UEFI-unlocked profile on 1 December 2026. The earlier throughput and saved-score results remain measurements, not a stability claim. See [known issues](KNOWN-ISSUES.md) and the sanitized incident evidence.
