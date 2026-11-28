# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Pure date/trace models. No actual readiness, registry, device or task call.
param([string]$HelperSource)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if(-not $HelperSource){$HelperSource=Join-Path $root 'windows\operator_helpers.ps1'}
. $HelperSource
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw "FAIL: $Name"};$script:checks++;Write-Host "PASS: $Name"}
function Denied([scriptblock]$Operation,[string]$Name){$failed=$false;try{&$Operation|Out-Null}catch{$failed=$true};Check $failed $Name}
$utc=([datetime]'2026-11-27T19:14:00Z').ToUniversalTime()
$json='{ "reboot_required": false, "installed_utc": "2026-11-27T19:14:00.0000000Z" }'
$originalCulture=[Threading.Thread]::CurrentThread.CurrentCulture
try {
    foreach($culture in @('de-CH','en-US','en-GB')){
        [Threading.Thread]::CurrentThread.CurrentCulture=[cultureinfo]::GetCultureInfo($culture)
        foreach($value in @('2026-11-27T19:14:00.0000000Z','2026-11-27T20:14:00+01:00',$utc,[datetimeoffset]::new($utc))){
            Check ((ConvertTo-ReviewedUtc $value) -eq $utc) "explicit string/typed timestamp retains the same UTC instant under $culture"
        }
        $installation=$json|ConvertFrom-Json
        Check ((ConvertTo-ReviewedUtc $installation.installed_utc) -eq $utc) "native JSON timestamp conversion is accepted under $culture"
    }
    Denied {ConvertTo-ReviewedUtc '11/27/2026 19:14:00'} 'locale display text cannot be mistaken for a committed UTC timestamp'
    Denied {ConvertTo-ReviewedUtc '2026-11-27T19:14:00'} 'timestamp text without an explicit timezone is refused'
    Denied {ConvertTo-ReviewedUtc ([datetime]::SpecifyKind($utc,[DateTimeKind]::Unspecified))} 'ambiguous typed DateTime is refused'
    Denied {ConvertTo-ReviewedUtc $null} 'missing timestamp is refused'
    $trace=[byte[]]::new(2176)
    foreach($entry in @(@(0,1347703623),@(4,1),@(8,2176),@(12,16))){[BitConverter]::GetBytes([uint32]$entry[1]).CopyTo($trace,[int]$entry[0])}
    $boot=$utc.AddHours(-1);$load=$utc.AddMinutes(-1)
    [BitConverter]::GetBytes([uint64]$boot.ToFileTimeUtc()).CopyTo($trace,60)
    [BitConverter]::GetBytes([uint64]$load.ToFileTimeUtc()).CopyTo($trace,52)
    $installation=$json|ConvertFrom-Json
    Check (Test-ReviewedInertEvidence $trace $boot $load.AddSeconds(-10) $utc.AddMinutes(1) $installation $null) 'real readiness model accepts the host-native JSON date type'
    $installation.reboot_required=$true
    Denied {Test-ReviewedInertEvidence $trace $boot $load.AddSeconds(-10) $utc.AddMinutes(1) $installation $null} 'typed installation timestamp cannot bypass an outstanding reboot'
    $installation.reboot_required=$false
    $pending=[pscustomobject]@{requested_utc=$utc}
    Denied {Test-ReviewedInertEvidence $trace $boot $load.AddSeconds(-10) $utc.AddMinutes(1) $installation $pending} 'typed replacement timestamp cannot bypass an outstanding reboot'
} finally { [Threading.Thread]::CurrentThread.CurrentCulture=$originalCulture }
Write-Host "Timestamp-host regression: $script:checks checks passed on PowerShell $($PSVersionTable.PSVersion); no machine action."
