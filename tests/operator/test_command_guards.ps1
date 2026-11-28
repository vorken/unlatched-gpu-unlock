# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
. (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'windows\operator_helpers.ps1')
$trace=[byte[]]::new(2176)
function Put([int]$Offset,[uint32]$Value){[BitConverter]::GetBytes($Value).CopyTo($trace,$Offset)}
$now=([datetime]'2026-11-27T18:00:00Z').ToUniversalTime();$boot=$now.AddHours(-1);$attempt=$now.AddMinutes(-11)
Put 0 1347703623;Put 4 1;Put 8 2176;Put 12 5
[BitConverter]::GetBytes([uint64]$boot.ToFileTimeUtc()).CopyTo($trace,60)
[BitConverter]::GetBytes([uint64]$now.AddMinutes(-10).ToFileTimeUtc()).CopyTo($trace,52)
$install=[pscustomobject]@{reboot_required=$false;installed_utc=$now.AddMinutes(-9).ToString('o')}
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw "FAIL: $Name"};$script:checks++;Write-Host "PASS: $Name"}
function Denied([scriptblock]$Operation,[string]$Name){$failed=$false;try{&$Operation|Out-Null}catch{$failed=$true};Check $failed $Name}
Check (Test-ReviewedInertEvidence $trace $boot $attempt $now $install $null) 'fresh inert installation can proceed without a requested reboot'
$install.reboot_required=$true
Denied {Test-ReviewedInertEvidence $trace $boot $attempt $now $install $null} 'installation reboot request blocks enrollment before that reboot'
$install.reboot_required=$false;$pending=[pscustomobject]@{requested_utc=$now.AddMinutes(-12).ToString('o')}
Denied {Test-ReviewedInertEvidence $trace $boot $attempt $now $install $pending} 'old-package removal reboot request also blocks enrollment'
$newBoot=$now.AddMinutes(-5);[BitConverter]::GetBytes([uint64]$newBoot.ToFileTimeUtc()).CopyTo($trace,60)
[BitConverter]::GetBytes([uint64]$now.AddMinutes(-4).ToFileTimeUtc()).CopyTo($trace,52);$install.reboot_required=$true
Check (Test-ReviewedInertEvidence $trace $newBoot $attempt $now $install $pending) 'later unarmed boot satisfies both replacement reboot requests'
Put 80 4
Denied {Test-ReviewedInertEvidence $trace $newBoot $attempt $now $install $pending} 'an armed startup receipt cannot count as inert validation'
Put 80 0;Put 84 4
Denied {Test-ReviewedInertEvidence $trace $newBoot $attempt $now $install $pending} 'a non-inert selected mode blocks enrollment'
Put 84 0
Denied {Test-ReviewedInertEvidence $trace $boot $attempt $now $install $null} 'another boot identity cannot satisfy inert validation'
[BitConverter]::GetBytes([uint64]$now.AddHours(-2).ToFileTimeUtc()).CopyTo($trace,52)
Denied {Test-ReviewedInertEvidence $trace $newBoot $attempt $now $install $pending} 'stale pre-install receipt cannot satisfy enrollment'
Denied {Test-ReviewedInertEvidence ([byte[]]::new(1)) $newBoot $attempt $now $install $pending} 'truncated startup data refuses enrollment'
$script:mockExit=0;$script:mockOutput='WARNING: Restart required. Do not arm. Finish the inert installation.'
function powershell.exe {$global:LASTEXITCODE=$script:mockExit;return $script:mockOutput}
$result=Invoke-ReviewedControl 'MODEL-CONTROLLER' Remove 'MODEL-RUN'
Check $result.RestartRequired 'controller reboot warning survives its child exit zero'
$script:mockOutput='Installed with Mode=0.'
$result=Invoke-ReviewedControl 'MODEL-CONTROLLER' InstallInert 'MODEL-RUN'
Check (-not $result.RestartRequired) 'normal child completion does not invent a reboot request'
$script:mockExit=5
Denied {Invoke-ReviewedControl 'MODEL-CONTROLLER' Stage 'MODEL-RUN'} 'nonzero child exit stops the command sequence'
Write-Host "Command readiness model: $script:checks checks passed; no controller, registry, task or GPU action."
