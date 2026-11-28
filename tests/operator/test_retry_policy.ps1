# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only retry/manual-task models. No live task, registry or GPU calls.
param([string]$RetrySource)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
. (Join-Path $root 'windows\boot_policy.ps1')
if($RetrySource){. $RetrySource}
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
function Denied([scriptblock]$Operation,[string]$Name){$denied=$false;try{&$Operation|Out-Null}catch{$denied=$true};Check $denied $Name}
$hostRoot=Join-Path $validation 'host'
$startup=[IO.File]::ReadAllBytes((Join-Path $hostRoot 'startup-retry.bin'))
$unlock=[IO.File]::ReadAllBytes((Join-Path $hostRoot 'unlock-retry.bin'))
$handoff=[IO.File]::ReadAllBytes((Join-Path $hostRoot 'handoff-retry.bin'))
$bootFile=([uint64](Get-BootWord $startup 16) -shl 32) -bor [uint64](Get-BootWord $startup 15)
$boot=[datetime]::FromFileTimeUtc([long]$bootFile)
$armLo=Get-BootWord $unlock 6;$armHi=Get-BootWord $unlock 7
$journal=New-RetryJournal 324478056 2252516576 $armLo $armHi
$j=Read-RetryJournal $journal
Check ($j.used -eq 0 -and $j.remaining -eq 5 -and $j.max -eq 5) 'fresh session has exactly five total attempts'
foreach($word in 0..15){
    $bad=[byte[]]$journal.Clone();$bad[$word*4]=$bad[$word*4] -bxor 1
    Denied {Read-RetryJournal $bad} ('journal corruption refuses at word '+$word)
}
function Put([byte[]]$Bytes,[int]$Word,[uint32]$Value){[BitConverter]::GetBytes($Value).CopyTo($Bytes,$Word*4)}
Put $journal 8 5;Put $journal 9 ([uint32]($bootFile -band 4294967295L));Put $journal 10 ([uint32]($bootFile -shr 32))
Put $journal 11 (Get-BootWord $unlock 4);Put $journal 12 (Get-BootWord $unlock 5);Put $journal 15 (Get-RetryChecksum $journal)
$spent=Read-RetryJournal $journal
Check ($spent.used -eq 5 -and $spent.remaining -eq 0) 'native fifth-attempt identity matches the shared PowerShell journal format'
$state=[pscustomobject]@{schema=2;driver_version='0.10.8.0';phase='pending';pending_attempt_id=$spent.attempt_id;retry_session_id=$spent.session_id;
    retry_max=5;retry_used=5;retry_remaining=0;retry_last_boot_filetime=$bootFile;arm_hex=$spent.arm_hex;baseline_sequence=0}
Check (Test-BootProof $startup $unlock $handoff $state $boot).valid 'real native fifth-attempt proof is accepted without clean-shutdown evidence'
foreach($field in @('retry_used','retry_last_boot_filetime','pending_attempt_id')){
    $bad=$state.PSObject.Copy()
    if($field -eq 'pending_attempt_id'){$bad.$field='1111222233334444'}else{$bad.$field=0}
    Check (-not (Test-BootProof $startup $unlock $handoff $bad $boot).valid) ('retry proof refuses wrong '+$field)
}
Check ((Test-BootProof $startup $null $null $state $boot).reason -notmatch 'Length') 'missing binary proof reports a structured reason instead of null.Length'
$serviceKey='MODEL-SERVICE';$statusKeys=@('MODEL-PRESENT','MODEL-ABSENT')
function Get-OptionalRegistryValue([string]$Key,[string]$Name){
    if($Name -eq 'PciTeardownRecord' -and $Key -in @('MODEL-PRESENT','MODEL-ABSENT')){return $null}
    if($Name -eq 'BootRetryJournal'){return ,$journal}
    if($Key -eq 'MODEL-SERVICE' -and $Name -eq 'StartupLatest'){return ,$startup}
    if($Key -eq 'MODEL-PRESENT' -and $Name -eq 'UnlockRecord'){return ,$unlock}
    if($Key -eq 'MODEL-PRESENT' -and $Name -eq 'PciHandoffRecord'){return ,$handoff}
    if($Key -eq 'MODEL-ABSENT'){return $null}
    throw 'LIVE REGISTRY ACCESS FORBIDDEN'
}
Check (Read-BootProof $state $boot).valid 'absent legacy alias cannot mask a valid current retry proof'
$savedHandoff=$handoff;$handoff=[byte[]]$handoff.Clone();Put $handoff 9 4
$failedHandoff=Read-BootProof $state $boot
Check (-not $failedHandoff.valid -and $failedHandoff.terminal) 'explicit current-attempt MSI handoff failure is terminal rather than retry-pending'
$handoff=$savedHandoff
$badState=$state.PSObject.Copy();$badState.baseline_sequence=999
Check ((Read-BootProof $badState $boot).reason -eq 'Startup admission') 'absent alias preserves the present scope diagnostic'
$raw=$state.PSObject.Copy();$raw.pending_attempt_id='1111222233334444'
$derived=Add-RetryState $raw
Check ($derived.pending_attempt_id -ceq $spent.attempt_id -and $derived.retry_remaining -eq 0) 'state follows the native current attempt and remaining budget'

# Test the actual no-trigger registration function through complete mocks.
$script:registered=$null;$script:taskExists=$false
function Get-ScheduledTask {param($TaskName,$ErrorAction) if($script:taskExists){[pscustomobject]@{TaskName=$TaskName}}}
function New-ScheduledTaskAction {param($Execute,$Argument) [pscustomobject]@{Execute=$Execute;Arguments=$Argument}}
function New-ScheduledTaskPrincipal {param($UserId,$LogonType,$RunLevel) [pscustomobject]@{UserId=$UserId;LogonType=$LogonType;RunLevel=$RunLevel}}
function New-ScheduledTaskSettingsSet {param($MultipleInstances,$ExecutionTimeLimit,[switch]$AllowStartIfOnBatteries,[switch]$DontStopIfGoingOnBatteries) [pscustomobject]@{MultipleInstances=$MultipleInstances;ExecutionTimeLimit=$ExecutionTimeLimit}}
function Register-ScheduledTask {param($TaskName,$Action,$Principal,$Settings,$Trigger)
    $script:registered=[pscustomobject]@{TaskName=$TaskName;Action=$Action;Principal=$Principal;Trigger=$Trigger;TriggerSupplied=$PSBoundParameters.ContainsKey('Trigger')}
}
$bootPayload='C:\MODEL\Protected\payload';$bootData='C:\MODEL\Protected\data'
Register-ReplenishTask
Check ($script:registered.TaskName -eq 'GpuUnlock-0.10.8-ReplenishBudget' -and -not $script:registered.TriggerSupplied) 'manual replenishment task has no trigger'
Check ($script:registered.Principal.UserId -eq 'SYSTEM' -and $script:registered.Principal.LogonType -eq 'ServiceAccount' -and $script:registered.Principal.RunLevel -eq 'Highest') 'manual task uses protected SYSTEM context'
Check ($script:registered.Action.Arguments -cmatch '-Action ReplenishBudget' -and $script:registered.Action.Arguments.Contains($bootPayload)) 'manual task action is the protected signed controller'
$script:taskExists=$true
Denied {Register-ReplenishTask} 'existing manual-task name is never overwritten'

# Manual replenishment model: disk writes only under its own build folder.
$model=Join-Path $validation ('retry-manual-model-'+[guid]::NewGuid().ToString('N'))
$bundle=Join-Path $model 'payload';$bootPayload=$bundle;$bootData=Join-Path $model 'data'
$RunDirectory=$bootData
[IO.Directory]::CreateDirectory($bundle)|Out-Null;[IO.Directory]::CreateDirectory($bootData)|Out-Null
[IO.File]::WriteAllText((Join-Path $bundle 'signing-manifest.json'),' {"persistent_arming_revision":5,"boot_policy_schema":2}')
$script:uptime=200000;$script:healthy=$true;$script:enableFails=$false;$script:mintFails=$false;$script:minted=0;$script:stopped=0
$script:values=@{AutoBootEnabled=0;Mode=0};$script:events=[Collections.Generic.List[string]]::new()
function Assert-FullBootPolicy {$script:events.Add('power-read')}
function Assert-BootInstalledImage {if(-not $script:healthy){throw 'MODEL_UNHEALTHY'};$script:events.Add('signed-installed-health-verified');return 'oem900.inf'}
function Get-BootUptimeMs {return [uint64]$script:uptime}
function Assert-BootTaskIdentity($Task) {$script:events.Add('exact-monitor-verified')}
function Invoke-BootLocked([scriptblock]$Operation){&$Operation}
function Set-Dword([string]$Name,[uint32]$Value){$script:values[$Name]=$Value;$script:events.Add('set:'+$Name+'='+$Value)}
function Flush-ServiceKey {$script:events.Add('flush')}
function Set-Mode([int]$Value){$script:values.Mode=$Value}
function New-FiveBootTicket([string]$Published,$Previous,[switch]$ResumeDisabled){if($script:mintFails){throw 'MODEL_MINT_FAIL'};$script:minted++;$script:values.Mode=4;$script:values.AutoBootEnabled=1;$script:events.Add('set:AutoBootEnabled=1')}
function Enable-ScheduledTask {param($TaskName,$ErrorAction) if($script:enableFails){throw 'MODEL_ENABLE_FAIL'};$script:events.Add('monitor-enabled')}
function Stop-BootEnrollment([string]$Reason){$script:stopped++;$script:values.Mode=0;$script:values.AutoBootEnabled=0}
Invoke-ReplenishBudget
Check ($script:minted -eq 1 -and $script:values.Mode -eq 4 -and $script:values.AutoBootEnabled -eq 1) 'manual task explicitly replenishes and arms a future full boot'
Check ($script:events.IndexOf('signed-installed-health-verified') -lt $script:events.IndexOf('set:AutoBootEnabled=1')) 'signed installation and current health checks precede arming'
$script:uptime=1000;$before=$script:minted
Denied {Invoke-ReplenishBudget} 'manual replenishment refuses before three healthy minutes uptime'
Check ($script:minted -eq $before) 'early refusal creates no ticket'
$script:uptime=200000;$script:healthy=$false
Denied {Invoke-ReplenishBudget} 'manual replenishment refuses unhealthy or unverified installed GPU stack'
$script:healthy=$true;$script:enableFails=$true
Denied {Invoke-ReplenishBudget} 'failed monitor enable after replenishment is surfaced'
Check ($script:values.Mode -eq 0 -and $script:values.AutoBootEnabled -eq 0 -and $script:stopped -eq 1) 'monitor-enable failure clears the newly armed future ticket'
$script:enableFails=$false;$script:mintFails=$true
Denied {Invoke-ReplenishBudget} 'failed replenishment is surfaced'
Check ($script:values.Mode -eq 0 -and $script:values.AutoBootEnabled -eq 0) 'failed replenishment leaves both native gates off'
$source=[IO.File]::ReadAllText((Join-Path $root 'windows\boot_retry.ps1'))
Check ($source -notmatch 'Restart-Computer|Start-ScheduledTask|pnputil|Get-PnpDevice|Write-.*MMIO') 'manual helper never starts tasks, reboots or touches GPU hardware directly'
Write-Output ('Retry/manual models: '+$script:checks+' checks passed; all task and registry operations mocked.')
