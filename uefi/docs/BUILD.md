<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Building and reviewing the source

The x64 EFI applications build with LLVM-mingw, freestanding clang, ld.lld and
the included pinned EDK2 headers. The reviewed toolchain snapshot is
`llvm-mingw-20261020-ucrt-x86_64`. Python 3 and Windows PowerShell/PowerShell 7
are used for the host checks. No command here flashes firmware, creates a
partition, writes boot variables, installs a task or runs the EFI unlock.

1. Obtain the three extracted **A15 PE32 module images** listed in
   BIOS-PROFILE.json locally. BIOS images and extraction output are not distributed.
   Generate the private header:

   ```powershell
   python -B uefi/tools/prepare_bios_fingerprints.py --pci-bus <PciBus-PE> --iommu <AmdNbioIOMMUDxe-PE> --root-bridge <PciRootBridge-PE>
   ```

   The exact whole-module hash, code hash, RVA, image size and code length
   must match. Wrong/A17 images are refused. Never commit the generated header.

2. Use the repository's existing `tools/prepare_firmware.py` with local pinned
   inputs and `--output uefi/payload/ASSETS`. The existing firmware manifest,
   generator, hashes and licence terms apply. The script is offline unless
   explicitly given `--download`; it never executes the NVIDIA installer.
   Payload files remain local and are excluded from source archives.
   First create the parent directory with
   `New-Item -ItemType Directory -Path uefi/payload` in a fresh checkout.

3. Build into the ignored local payload/verification directories:

   ```powershell
   $env:UNLATCHED_TOOLCHAIN = '<local LLVM-mingw directory>'
   & ./uefi/source/Build.ps1 -Toolchain $env:UNLATCHED_TOOLCHAIN
   & ./uefi/source/Build-Bootstrap.ps1 -Toolchain $env:UNLATCHED_TOOLCHAIN
   ```

4. For host integration tests only, provide the exact local board VBIOS NVGI
   fixture as `UNLATCHED_VBIOS`. Validate.py verifies its pinned hash and
   extracts a host PROM fixture. It is not part of the public source:

   ```powershell
   $env:UNLATCHED_VBIOS = '<local saved board VBIOS>'
   python -B uefi/source/Validate.py
   python -B uefi/source/ValidateAuto.py
   python -B uefi/source/ValidateBootstrap.py
   powershell -NoProfile -File uefi/operator/Test-Models.ps1 -OutputDirectory ./build/uefi-models-ps51
   pwsh -NoProfile -File uefi/operator/Test-Models.ps1 -OutputDirectory ./build/uefi-models-ps7
   ```

   These models replace OS/firmware/disk/task boundaries with mocks. The
   generated local fixtures are needed before the controller model runs.
   Use a fresh output directory for each run. No hardware-test claim follows
   from passing host models.

## Exact-profile adaptation

Read the [tested boot layout and identity bindings](BOOT-LAYOUT.md) and
[transport/IOMMU walkthrough](TECHNICAL.md) before interpreting the synthetic
profile. The published geometry and EFI file paths are retained from the tested
layout; unique identifiers are placeholders.

The [integration map](../INTEGRATION-MAP.json) lists binding points and command
prerequisites. The [AI workflow](AI-WORKFLOW.md) connects symptoms to source
guards and explains the inspect/adapt/build sequence.

The synthetic source/Windows GPT identities in auto_protocol.h and Protocol.cs
are deliberately not an enrolled layout. Identity.ps1 refuses live use.
The remaining geometry, device, A15 firmware and 617.42 driver gates remain
narrow. The controller is reference source for review and adaptation; a generic
installer is not included. A real adaptation requires independently reviewed disk/partition/
device-path identity, firmware comparisons, protected manifest/task deployment,
recovery and hardware validation. Do not change only a GUID or bypass a gate
and call that support for another machine.

The protocol uses a 96-byte NV bank, a 176-byte current-boot receipt and 24-byte load options.
The vendor namespace is a protocol constant; the synthetic disk identities are
examples. `fs0:` numbering is not an identity check. A17 fails the existing
comparisons; no firmware-update adaptation is included.
