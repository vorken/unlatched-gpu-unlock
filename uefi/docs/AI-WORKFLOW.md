<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-12-01: diagnosis, binding and build workflow for fork maintainers and coding assistants. -->
# Diagnosis, adaptation and build workflow

Start with the repository [AGENTS.md](../../AGENTS.md), the
[technical walkthrough](TECHNICAL.md) and [INTEGRATION-MAP.json](../INTEGRATION-MAP.json).
The map has stable repository paths, source symbols, profile dependencies,
build commands and symptom-to-check relationships. Treat it as navigation
metadata, not a live readiness result. A fork should update it when changing
the corresponding code.

## 1. Identify the layer before proposing a fix

Record the exact Git commit, chosen Windows/UEFI path, laptop/board/GPU model,
firmware version, driver version, display topology and boot method. Establish
whether the question concerns source/build, enrollment, preboot execution,
Windows handoff, measured rate or later stability.

Read the relevant source before treating a failed gate as a defect. In this
public UEFI profile, `Get-Gu970Disk` refuses deployment deliberately. Missing
GPU endpoint PCI-I/O publication is expected in the captured hybrid mode.
Initially zero DMA permissions are expected before the verified grant phase.
These observations require different responses.

| Observation | Inspect next | Interpretation |
| --- | --- | --- |
| Profile not enrolled | `operator/Identity.ps1`, local identity inventory | Public profile refusal; no working installation is implied |
| Missing endpoint PCI-I/O | `root_transport.c`, observer preamble and hybrid policy | Expected obstacle on this profile; the IOMMU can still be present |
| Firmware fingerprint/context mismatch | BIOS profile, generator inputs, `DpPreamble` | Different or unproven firmware path; do not ignore the comparison |
| Map succeeds, engine does not start | `GuRootPrepare`, map length/token, `UrSnapshot` and grant proof | Mapping success is not permission success |
| Owned leaf/neighbor mismatch | `UrTablesCheck`, current context and prior map callback | Ownership proof failed; retain the original failure evidence |
| Unproven cleanup or unsafe halt | `GuRootFinish`, containment and live allocations | Resources must not be freed or handed off on an assumption |
| Windows starts but no current unlock proof | Dispatcher trace, policy/receipt/session and protected request | The boot may be fallback or proof may not match this boot |
| Healthy proof but lower absolute MMA rates | Controls, clocks, GPU/display load, temperature and power telemetry | Compare unlocked ratios and contention before assuming a partial unlock |
| Hang/reset after a successful boot | Windows events/dump times and known issues | Startup proof is not long-duration stability evidence |

The exact symbols and files are enumerated in the JSON map. Read error paths as
well as success paths. A dispatcher's progress trace is not the engine receipt.
An old `engine=0` line does not establish a current unlock.

## 2. Inspect the actual attachment points

The [layout guide](BOOT-LAYOUT.md) documents the tested 970 ESP placement and
EFI paths. Read-only Windows inventory can identify local disks and partitions:

```powershell
Get-Disk | Select-Object Number,FriendlyName,PartitionStyle,Size,LogicalSectorSize,PhysicalSectorSize,IsBoot,IsSystem
Get-Partition -DiskNumber <selected-local-disk-number> | Select-Object PartitionNumber,Guid,GptType,Offset,Size,DriveLetter
```

Replace the placeholder with the selected disk after inspection. These commands
do not create, format, resize or mount a partition. Preserve full local identities
in the local adaptation record; they need not be posted in public issues.

Keep storage and GPU attachment separate. Storage binding selects the source
ESP and original Windows loader using GPT identity, geometry and matching NVMe
device paths. GPU binding selects the root bridge, GPU/audio/parent PCI state,
firmware IOMMU context and display policy. A working `fs0:` path does not prove
either complete binding.

## 3. Enumerate the complete change set

Use `profile_dependencies` in the JSON map as a checklist:

- Storage identities and geometry appear in native route checks, dispatcher
  load-option checks, the C# protocol, Windows volume paths and layout verification.
- Firmware dependencies include the locally generated comparison arrays,
  private callback/global relationships and the supported translation format.
- GPU/display dependencies include PCI identities/topology, BAR/profile state,
  exact framebuffer policy and the native application setup.
- Windows dependencies include the selected NVIDIA instance/image/INF,
  signing/VBS readiness, protected request, payload manifest, tasks and ACLs.

Changing one placeholder does not update this set. A local deployable fork also
needs its own reviewed payload manifest and protected enrollment; the published
source does not supply the private deployed installation. Keep profile changes
separate from engine/transport changes so their effects can be reviewed.

## 4. Prepare local inputs and build offline

Run from the repository root. The JSON map lists commands and prerequisites;
[BUILD.md](BUILD.md) explains their input and output paths.

1. Locate the pinned LLVM-mingw toolchain and set `UNLATCHED_TOOLCHAIN` locally.
2. Supply the three exact extracted A15 PE module images. Generate the private
   comparison header; do not commit its proprietary bytes.
3. Prepare the exact firmware assets using `tools/prepare_firmware.py` with
   `--inputs <local-input-directory>` and `--output uefi/payload/ASSETS`.
   Create the payload parent directory first. The tool's pinned input manifest
   and licensing/provenance remain authoritative; it never runs the installer.
4. Build the engine application and dispatcher using the commands below.
5. For the host models, provide the pinned local board VBIOS fixture through
   `UNLATCHED_VBIOS`, then follow the validation sequence in the build guide.

```powershell
& ./uefi/source/Build.ps1 -Toolchain $env:UNLATCHED_TOOLCHAIN
& ./uefi/source/Build-Bootstrap.ps1 -Toolchain $env:UNLATCHED_TOOLCHAIN
```

Build outputs, generated fingerprints and fixtures remain local. A successful
PE build does not enroll the boot route or establish another profile's behavior.
For the Windows filter, use [its build guide](../../docs/BUILD.md); its WDK/KMDF,
signing, DMA ownership and five-attempt policy are separate from UEFI.

## 5. Validate the actual change

For documentation/map edits, check JSON syntax, paths/symbol references, links,
the exact diff and the strict source scanner. No new GPU test is implied.
For native/profile changes, use the affected host/fault models, permission and
ownership assertions, PE checks and controller models described in BUILD.md.
Use fresh local validation outputs and preserve earlier completed evidence.

Any later hardware result must pair its exact binaries/profile with current
session, epoch, attempt, source/target and boot identity. Require cleanup proof
before claiming handoff; evaluate protected Windows acknowledgement separately.
MMA measures tensor rate. UltraBERT measures the selected application case.
Neither replaces the other or the remaining stability/recovery tests.

## Useful questions to give a coding assistant

- “Trace this error from the JSON diagnostic map to the source guard; explain
  the failed assumption before proposing changes.”
- “List every storage, firmware, GPU/display and Windows binding that differs
  from this local inventory. Do not make deployment changes yet.”
- “Prepare an offline build plan using the pinned inputs, then identify the
  models needed for this exact diff.”
- “Check whether this receipt belongs to this boot and enrollment, then
  distinguish handoff proof from measured tensor throughput.”

The current evidence limits and overnight TDR remain in [KNOWN-ISSUES.md](KNOWN-ISSUES.md).
Do not turn an untested case or observed failure into a pass by rewriting metadata.
