<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: correct r5 validation scope and source release status. -->
# Offline build and validation

Use Windows x64, Windows PowerShell 5.1 and PowerShell 7 (for both-host timestamp
regressions), Python 3.14, an x64 clang capable of Windows host binaries
(the development toolchain was llvm-mingw), Visual Studio Build Tools with
the C++ workload, Windows SDK 10.0.26100, and WDK 10.0.26100 including KMDF
1.35 and `tools/<version>/x64/infverif.exe`. The WDK argument is the directory
containing Include, Lib, bin and tools. No global path or personal directory
is assumed. The MSVC build script locates the installed Build Tools via vswhere.

```powershell
Set-Location -LiteralPath 'C:\src\unlatched-gpu-unlock'
python -B .\tools\verify.py --clang 'C:\toolchains\llvm-mingw\bin\clang.exe' --wdk-root 'C:\toolchains\wdk' --output .\build\validation
```

The verifier writes logs, RESULT.json and a local unsigned review delivery
under the chosen output. It checks 13 native suites (62 retained PASS checks after
removing the retired helper's one guard), operator/policy/recovery/configuration
models, 27 negative variants, the shutdown registry leaf, both WDK analysis variants,
both INFs and VerifyFiles. Native driver sources match reviewed r5 after removing
only added dated-notice lines; the engine/DMA/cold/reset/MSI core remains the
proven path, while r5 native arming is a distinct policy change. License texts are hash-pinned. Operatorfix1's
real hidden-parent regression and locale/timestamp checks run as well; the
regressions must also reject the corresponding old code. Supply `--pwsh`
if PowerShell 7 is not on PATH.

Only the native suite:

```powershell
python -B .\windows\tests\dma_lifecycle\run.py --cc 'C:\toolchains\llvm-mingw\bin\clang.exe' --out .\build\host
```

Only the unlock image:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\windows\build_driver.ps1 -WdkRoot 'C:\toolchains\wdk' -UnlockAttempt -Analyze
```

An explicit build variant is required. `-PnpDriver` builds the no-engine cold
variant; other diagnostic/library selectors are development components, with
no packaged deployment procedure. The old Windows executable/helper is gone.

## Firmware, local preparation only

No firmware is needed for the fake-device host suite. For a separately reviewed
local hardware delivery, the portable helper verifies pinned cached inputs
and creates the five assets. The NVIDIA-installer route was tested end to end
on native Windows; the `.run` file is parsed as an archive and never executed.
Offline is the default:

```powershell
python -B .\tools\prepare_firmware.py --inputs 'C:\UnlatchedCache\inputs' --installer 'C:\UnlatchedCache\inputs\NVIDIA-Linux-x86_64-610.43.03-no-compat32.run' --output 'C:\UnlatchedCache\assets'
```

The input directory needs the pinned kernel-module-source archive. The exact
installer input URL/hash and required GSP/license hashes are recorded in
firmware/installer-input.json. This pin identifies the preserved input used
for the hardware-tested assets; it is not a publisher signature.

Omitting `--installer` retains the inherited pinned nvidia-utils package route.
Its third-party download did not match the recorded SHA during preparation
and was refused; never remove the hash check to accept different bytes. Use
the validated local installer route instead. `--download` explicitly permits
fetching the source/archive package, and does not download or execute an installer.
The script
does not execute NVIDIA installers or extract arbitrary archive trees. It
reads only two pinned generated source members, runs the existing generators,
verifies all five output hashes and retains the hash-checked NVIDIA-LICENSE.
Use a fresh output directory.
The small source cache is retained beside the output; nothing is installed.
See firmware/NOTICE.md before any redistribution. Source licensing is not
blanket firmware redistribution permission.

## Source archive

```powershell
python -B .\tools\check_publication.py
python -B .\tests\publication\test_gate_waivers.py
python -B .\tools\check_publication.py --require-release-ready
python -B .\tools\package_source.py --output .\build\unlatched-source-review.zip
```

The strict source readiness command passes for the reviewed release metadata,
including explicit publication waivers for the four untested hardware cases. It
still refuses missing evidence, final approval or unwaived requirements.
A pass means source publication readiness; it is not complete hardware or
production-driver certification and never uploads anything.
Build outputs, raw audits, keys/certificates, archives, firmware, model weights
and datasets are excluded. The only .bin exceptions are seven exact hash-pinned
driver record fixtures. Check the eventual Git staged list/history as well.
