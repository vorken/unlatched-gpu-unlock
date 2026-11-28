# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$PolicySource,[string]$ViewerSource,[ValidateSet('All','Teardown','Viewer')][string]$Case='All')
# Saved-file tests only; no source entry point or actual machine boundary runs.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
if(-not $PolicySource){$PolicySource=Join-Path $root 'windows\boot_policy.ps1'}
if(-not $ViewerSource){$ViewerSource=Join-Path $root 'windows\show_unlock_status.ps1'}
foreach($path in @($PolicySource,$ViewerSource)){
    $t=$null;$e=$null;$ast=[Management.Automation.Language.Parser]::ParseFile($path,[ref]$t,[ref]$e)
    if(@($e).Count){throw 'Source syntax error'}
    foreach($fn in $ast.FindAll({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst]},$true)){
        . ([scriptblock]::Create($fn.Extent.Text))
    }
}
$script:checks=0
function Check([bool]$Condition,[string]$Name){if(-not $Condition){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
if($Case -in @('All','Teardown')){
    $fixtures=Join-Path $PSScriptRoot 'fixtures'
    $before=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-startup-accepted.bin'))
    $script:startup=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-startup-overflow.bin'))
    $unlock=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-unlock.bin'))
    $handoff=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-handoff.bin'))
    $historic=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-historical-teardown.bin'))
    $current=[byte[]]$historic.Clone()
    [BitConverter]::GetBytes((Get-BootWord $unlock 4)).CopyTo($current,12)
    [BitConverter]::GetBytes((Get-BootWord $unlock 5)).CopyTo($current,16)
    $state=[IO.File]::ReadAllText((Join-Path $fixtures 'r3-consumed-ticket.json'))|ConvertFrom-Json
    $stamp=([uint64](Get-BootWord $before 16) -shl 32) -bor [uint64](Get-BootWord $before 15)
    $boot=[datetime]::FromFileTimeUtc([long]$stamp)
    $anchor=New-BootWatchAnchor $before $unlock $handoff $state $boot
    $serviceKey='MODEL:SERVICE';$statusKeys=@('MODEL:first','MODEL:second')
    $script:rows=@{}
    foreach($key in $statusKeys){$script:rows[$key]=@{UnlockRecord=$unlock;PciHandoffRecord=$handoff;PciTeardownRecord=$null}}
    function Get-OptionalRegistryValue([string]$Path,[string]$Name){
        if($Path -eq 'MODEL:SERVICE' -and $Name -eq 'StartupLatest'){return ,$script:startup}
        if(-not $script:rows.ContainsKey($Path)){throw 'REAL REGISTRY READ FORBIDDEN'}
        return ,$script:rows[$Path][$Name]
    }
    $script:rows['MODEL:second'].PciTeardownRecord=$current
    Check (-not(Read-BootWatchProof $state $boot $anchor).valid) 'matching release in second scope cannot be hidden by valid first scope'
    $script:rows['MODEL:first'].PciTeardownRecord=$current;$script:rows['MODEL:second'].PciTeardownRecord=$null
    Check (-not(Read-BootWatchProof $state $boot $anchor).valid) 'matching release in first scope cannot be hidden by valid second scope'
    $script:rows['MODEL:first'].PciTeardownRecord=$historic
    Check (Read-BootWatchProof $state $boot $anchor).valid 'only historical releases leave unchanged accepted proof valid'
    $script:rows['MODEL:second'].PciTeardownRecord=[byte[]]$current[0..19]
    Check (-not(Read-BootWatchProof $state $boot $anchor).valid) 'truncated matching-attempt release is still a cancellation'
    $script:rows['MODEL:second'].PciTeardownRecord=$null
    $bad=[byte[]]$unlock.Clone();$bad[100]=$bad[100] -bxor 1
    $script:rows['MODEL:first'].UnlockRecord=$bad;$script:rows['MODEL:second'].PciHandoffRecord=[byte[]]::new(1)
    Check (-not(Read-BootWatchProof $state $boot $anchor).valid) 'records from different scopes cannot be combined into a proof'
}
if($Case -in @('All','Viewer')){
    $boot=([datetime]'2026-11-27T20:24:34Z').ToUniversalTime();$now=$boot.AddMinutes(10)
    $detail=@{phase='watch';sampled_utc=$now.AddSeconds(-10).ToString('o');proof_valid=$false;
        proof_reason='model matching release';nvidia_problem=43;nvidia_healthy=$false;
        nvidia_query_error='model query';startup_dropped=216}
    $state=@{schema=1;driver_version='0.10.8.0';phase='disabled';pending_attempt_id='1111222233334444';
        disabled_reason='NVIDIA health or same-boot evidence was lost after acknowledgement';
        disabled_utc=$now.ToString('o');disabled_details=$detail;armed_in_boot_utc=$boot.ToString('o');
        last_acknowledged=@{attempt_id='aaaabbbbccccdddd';boot_utc=$boot.ToString('o');startup_sequence=18}}
    $values=@{Mode=0;AutoBootEnabled=0;AutoBootState=(ConvertTo-Json -InputObject $state -Depth 8 -Compress)}
    $result=Get-UnlockStatusModel $values $boot $now
    $saved=Get-StatusField $result failure_details
    Check ($null -ne $saved -and (Get-StatusField $saved proof_reason) -eq 'model matching release') 'viewer preserves recorded proof failure details'
    Check ((Get-StatusField $saved nvidia_problem) -eq 43 -and (Get-StatusField $saved startup_dropped) -eq 216) 'viewer JSON retains separate NVIDIA failure and diagnostic counters'
    $text=(Format-UnlockStatus $result) -join [Environment]::NewLine
    Check ($text -like '*model matching release*' -and $text -like '*43*') 'visible fallback text includes proof reason and recorded NVIDIA code'
    Check (-not $result.monitor_healthy -and -not $result.next_full_boot_ticket_present -and -not $result.runtime_tensor_rate_verified) 'failure diagnostics never imply active arming or measured throughput'
    $state.Remove('disabled_details');$values.AutoBootState=ConvertTo-Json -InputObject $state -Depth 8 -Compress
    $result=Get-UnlockStatusModel $values $boot $now
    Check ($null -eq (Get-StatusField $result failure_details)) 'old r3 generic fallback remains readable without invented details'
}
Write-Output ('Review fix models: '+$script:checks+' checks passed; saved files only.')
