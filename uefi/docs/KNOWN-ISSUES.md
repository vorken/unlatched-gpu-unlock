<!-- SPDX-License-Identifier: GPL-2.0-only -->
# UEFI known issues and evidence limits

## Overnight graphics failure — 1 December 2026

**Unresolved.** The private exact-profile, UEFI-unlocked boot developed a graphics
hang after about 10 hours 36 minutes. All screens, including the AMD-driven
internal panel, stayed black. Background work was running; that observation
does not identify an application as the trigger.

| Time, Europe/Zurich | Preserved dump or event |
| --- | --- |
| 08:47:47.990 | Graphics deadlock live dump, `0x193`, `dxgkrnl!ProcessDeadlockThread` |
| 08:50:51.498 | NVIDIA engine timeout live dump, `0x141` |
| 08:50:52–58 | Repeated NVIDIA reset, forced-reset and restart events |
| 08:51:06.376 | Graphics watchdog live dump, `0x193` |
| 08:51:58.180 | Fatal `0x116 VIDEO_TDR_FAILURE`, bucket `nvlddmkm.sys` |
| 08:52:19.500 | New Windows boot |

The final stack reaches `TdrBugcheckOnTimeout` through the adapter-reset path.
The last operation returned `0xC000009A` (insufficient resources), which does not
by itself identify exhausted RAM/VRAM. The dump records no full-system sleep
transitions. It does not establish the GPU's power state or the original trigger.
Driver, hardware, GPU power-state and unlocked-state effects have not been isolated.

After the reboot, current-boot EFI engine/cleanup proof and healthy seven-attempt
renewal passed. No new MMA benchmark was run during the investigation.
Recovery on that boot is not evidence that the overnight failure is fixed.

Three watchdog dumps and the final crash dump were preserved and analysed
with Microsoft symbols. Only [sanitized findings](evidence/overnight-graphics-failure-20261201.json)
and their hashes are published. Memory dumps, personal paths, device instances
and storage identities are excluded. The next useful isolation is a matched
stock/unlocked idle and display-return comparison under the same conditions;
it has not been performed.

## Other limits

- All-seven exhaustion, many repeated cycles and general recovery remain untested.
- Persistence across GPU power loss, sleep or D3cold remains unestablished.
- A15 firmware comparisons remain exact; the current gate rejects A17.
- The public storage/GPU profile is synthetic and deliberately refuses deployment.
- The latest SSD log's exact on-media durability was not independently verified.
- Short MMA rates and four saved-score checks do not establish long stability or general accuracy.
- The latest UEFI 1 × 2K inference case regressed 29.6%; larger-context gains do not remove that result.
- Both UEFI inference runs reached 87°C with sampled thermal slowdown.

These limits are independent of the older Windows driver's publication waivers.
General compatibility and production stability remain unestablished.
