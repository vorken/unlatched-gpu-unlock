<!-- SPDX-License-Identifier: GPL-2.0-only -->
# UEFI known issues and evidence limits

## Overnight graphics failure — 1 December 2026

**Unresolved.** My private exact-profile, UEFI-unlocked boot developed a graphics
hang after about 10 hours 36 minutes. All screens, including the AMD-driven
internal panel, stayed black. I had background work running; that fact does not establish an application
as the trigger.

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
I have not isolated driver, hardware, GPU power-state or unlocked-state effects.

After the reboot, current-boot EFI engine/cleanup proof and healthy seven-attempt
renewal passed. I did not run a new MMA benchmark during the investigation.
Recovery on that boot is not evidence that the overnight failure is fixed.

I preserved and analysed three watchdog dumps and the final crash dump with
Microsoft symbols. I publish only [sanitized findings](evidence/overnight-graphics-failure-20261201.json)
and their hashes, not memory dumps, personal paths, device instances or storage
identities. The next useful isolation is a matched stock/unlocked idle and
display-return comparison under the same conditions; I have not performed it.

## Other limits

- I have not demonstrated all-seven exhaustion, many repeated cycles or general recovery.
- I have not established persistence across GPU power loss, sleep or D3cold.
- A15 firmware comparisons remain exact; the current gate rejects A17.
- The public storage/GPU profile is synthetic and deliberately refuses deployment.
- The latest SSD log's exact on-media durability was not independently verified.
- Short MMA rates and four saved-score checks do not establish long stability or general accuracy.
- The latest UEFI 1 × 2K inference case regressed 29.6%; larger-context gains do not remove that result.
- Both UEFI inference runs reached 87°C with sampled thermal slowdown.

These limits are independent of the older Windows driver's publication waivers.
I do not describe this source as generally compatible or production-stable.
