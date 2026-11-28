<!-- SPDX-License-Identifier: GPL-2.0-only -->
<!-- Modified for Unlatched, 2026-11-28: r5 reviewfix1 private release preparation. -->
<!-- SPDX-License-Identifier: GPL-2.0-only -->
# Recovery for 0.10.8 r5 reviewfix1

Read this before a separately authorized signed installation. The source
verifier never installs. The filter targets NVIDIA; a kernel crash can still
stop the entire OS. Recovery must work without signature trust, healthy NVIDIA
or Python. No AMD/iGPU, UEFI/MUX or platform-reset change is part of recovery.

## Disable future arming in installed Windows or Safe Mode

In Administrator PowerShell, use the exact delivery and original run folder:

```powershell
Set-Location -LiteralPath 'C:\UnlatchedCache\signed-review'
$run = Join-Path (Get-Location).Path 'run'
# For the portable controller, use the exact original task target and signer.
$gpu = Read-Host 'Exact original NVIDIA instance ID'
$signer = Read-Host 'Exact original signing certificate thumbprint'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\UnlockAttempt-Control.ps1 -Action DisableBoot -RunDirectory $run -GpuInstanceId $gpu -SignerThumbprint $signer
if ($LASTEXITCODE -ne 0) { throw 'Inspect recovery errors before continuing' }
```

DisableBoot durably clears AutoBootEnabled before Mode=0, verifies the values
and disables the monitor. It does not undo the current GPU state or restart.
If the helper is unavailable, emergency commands in the installed OS are:

```console
reg add HKLM\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters /v AutoBootEnabled /t REG_DWORD /d 0 /f
reg add HKLM\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters /v Mode /t REG_DWORD /d 0 /f
schtasks /Change /TN GpuUnlock-0.10.8-BootHealth /DISABLE
schtasks /Change /TN GpuUnlock-0.10.8-ReplenishBudget /DISABLE
schtasks /End /TN GpuUnlock-0.10.8-ReplenishBudget
```

Inspect errors. Manual reg add does not provide the helper's explicit flush
and readback contract. Do not generate a new automatic ticket during recovery.

## If Windows cannot start: WinRE offline SYSTEM hive

Use Advanced options → Command Prompt. Identify the installed Windows volume;
WinRE letters can differ. **D: below is an example**, not a default to assume:

```console
dir D:\Windows\System32\config\SYSTEM
reg load HKLM\GPUUNLOCK_OFFLINE D:\Windows\System32\config\SYSTEM
reg query HKLM\GPUUNLOCK_OFFLINE\Select /v Current
```

Check every command result. Current=0x1 selects ControlSet001; 0x2 selects
ControlSet002. Substitute that exact name for ControlSet00N:

```console
reg add HKLM\GPUUNLOCK_OFFLINE\ControlSet00N\Services\GpuUnlockPnp\Parameters /v AutoBootEnabled /t REG_DWORD /d 0 /f
reg add HKLM\GPUUNLOCK_OFFLINE\ControlSet00N\Services\GpuUnlockPnp\Parameters /v Mode /t REG_DWORD /d 0 /f
reg query HKLM\GPUUNLOCK_OFFLINE\ControlSet00N\Services\GpuUnlockPnp\Parameters /v AutoBootEnabled
reg query HKLM\GPUUNLOCK_OFFLINE\ControlSet00N\Services\GpuUnlockPnp\Parameters /v Mode
reg unload HKLM\GPUUNLOCK_OFFLINE
```

Both values must read 0. Handle errors and successfully unload before leaving.
WinRE's own HKLM\SYSTEM belongs to the recovery OS. The disabled native gate
blocks an existing task from authorizing an automatic engine attempt. Once
the installed OS is recovered, DisableBoot/ResetBoot handles its exact task.

## Remove only this delivery's saved INF

Preserve published-inf.txt, RECOVERY-COMMANDS.txt, collections and protected
ProgramData evidence. The saved OEM name, source INF hash and this delivery
must agree; r2 through r5 all use DriverVer 0.10.8.0, so version/date alone is
insufficient. Prefer the delivery's controller:

```powershell
Set-Location -LiteralPath 'C:\UnlatchedCache\signed-review'
$run = Join-Path (Get-Location).Path 'run'
# For the portable controller, use the exact original task target and signer.
$gpu = Read-Host 'Exact original NVIDIA instance ID'
$signer = Read-Host 'Exact original signing certificate thumbprint'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\UnlockAttempt-Control.ps1 -Action Remove -RunDirectory $run -GpuInstanceId $gpu -SignerThumbprint $signer
if ($LASTEXITCODE -ne 0) { throw 'Exact removal failed; preserve evidence' }
```

Manual `pnputil /delete-driver oemNN.inf /uninstall` requires first verifying
that exact saved OEM file/hash against this delivery. Do not paste oemNN.inf
literally, guess a number, or delete NVIDIA/AMD packages by broad match.
PnPUtil in WinRE does not target the installed OS store. If offline removal
is necessary, identify the exact package and installed image with DISM's
`/Image:<verified volume>` and Get-Drivers/Get-DriverInfo before Remove-Driver.

## Archive a failed enrollment and explicitly start fresh

After reviewing the failure, in Administrator installed Windows:

```powershell
Set-Location -LiteralPath 'C:\UnlatchedCache\signed-review'
$run = Join-Path (Get-Location).Path 'run'
# For the portable controller, use the exact original task target and signer.
$gpu = Read-Host 'Exact original NVIDIA instance ID'
$signer = Read-Host 'Exact original signing certificate thumbprint'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\UnlockAttempt-Control.ps1 -Action ResetBoot -RunDirectory $run -GpuInstanceId $gpu -SignerThumbprint $signer
if ($LASTEXITCODE -ne 0) { throw 'Reset failed; inspect retained evidence' }
```

ResetBoot first durably disables both gates, verifies/stops the matching SYSTEM
boot task and manual refill task, checks the protected directory tree without following reparse points,
archives it as a protected sibling GpuUnlock-0.10.8-archive-<unique id>, saves
the task definition, and unregisters those exact tasks. There is no recursive
deletion. Keep the printed archive and original run folder. Foreign tasks or
unsafe/missing evidence are refused. If native disable cannot be persisted,
cleanup stops and reports the error; use the reviewed recovery path.

ResetBoot never reenrolls. Establish a healthy inert installation again, then
explicitly EnableBoot with the exact GPU instance and signer. Do not simply
re-enable the old task or blindly delete ProgramData.

## Token, fallback and bugcheck limits

Manual one-shot Arm retains its existing marker protocol. Automatic policy 4
instead requires a valid registry journal, mandatory Fill flush/readback and
AutoBootEnabled=1; there is no marker-only or AcceptReplayRisk escape for it.
Five eligible attempts are counted at the Fill. A pre-Fill crash spends no GPU
attempt. Exhaustion or explicit failure makes future full boots inert; manual
refill is an explicit separate action and should never run during recovery.

DisableBoot clears the native gates and disables automatic BootHealth. The
no-trigger manual task does not run by itself. For retained-installation
recovery/removal, ResetBoot also disables/stops the manual task, forces both
gates inert again, archives the evidence and unregisters the exact tasks.
Do not run the refill task during emergency recovery. If a worker was already
running, inspect errors and use the full ResetBoot route before re-enrollment.
No particular crash/recovery outcome has yet been demonstrated for r5.

Bugcheck **0xE2475501** is an intentional fail-stop when reset/DMA safety could
not be established. Unsafe resources are retained; the code alone does not
prove recovery or a particular NVIDIA failure cause. Parameter 1 groups:

| Reason | Meaning |
| --- | --- |
| 1, 5, 6, 7, 9, 10, 11, 12, 13 | Firmware DMA might remain active before resource release |
| 2, 3, 4 | A required reset did not complete safely |
| 8 | Removal while launched firmware could still transfer |

Preserve dumps/raw records privately. After a failed GPU attempt retain the
existing full-shutdown precaution before recovery testing; shutdown does not
prove which GPU rails lost power. Verify the inert state again. Firmware is
shared and should remain unless no other experiment needs it. No ROM is
flashed; the cold Command span and guarded MSI replay do write configuration.
