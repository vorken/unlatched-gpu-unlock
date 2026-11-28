# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$PolicySource)
# Offline only. Real worker over model files; registry/task/PnP/clock are mocked.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
if(-not $PolicySource){$PolicySource=Join-Path $root 'windows\boot_policy.ps1'}
. $PolicySource
$model=Join-Path $validation ('watch-model-'+[guid]::NewGuid().ToString('N'))
$bootInstallRoot=Join-Path $model 'installed';$bootPayload=Join-Path $bootInstallRoot 'payload';$bootData=Join-Path $bootInstallRoot 'data'
$bundle=$bootPayload;$RunDirectory=$bootData;$serviceKey='Registry::MODEL\Parameters';$statusKeys=@('Registry::MODELSTATUS')
[IO.Directory]::CreateDirectory($bootData)|Out-Null
[IO.Directory]::CreateDirectory((Join-Path $bundle 'package'))|Out-Null
$script:installed=Join-Path $model 'installed-driver.sys'
[IO.File]::WriteAllBytes($script:installed,[byte[]](1,2,3,4))
[IO.File]::WriteAllBytes((Join-Path $bundle 'package\gpuunlock_pnp.sys'),[byte[]](1,2,3,4))
function Get-Sha([string]$Path){
    $stream=[IO.File]::OpenRead($Path);$hash=[Security.Cryptography.SHA256]::Create()
    try{return ([BitConverter]::ToString($hash.ComputeHash($stream))).Replace('-','').ToLowerInvariant()}
    finally{$stream.Dispose();$hash.Dispose()}
}
function Put([byte[]]$Bytes,[int]$Word,[uint32]$Value){[BitConverter]::GetBytes($Value).CopyTo($Bytes,$Word*4)}
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
function Denied([scriptblock]$Body,[string]$Name){$denied=$false;try{&$Body|Out-Null}catch{$denied=$true};Check $denied $Name}
$startup=[IO.File]::ReadAllBytes((Join-Path $validation 'host\startup-auto.bin'))
$unlock=[IO.File]::ReadAllBytes((Join-Path $validation 'host\unlock-auto.bin'))
$handoff=[IO.File]::ReadAllBytes((Join-Path $validation 'host\handoff-auto.bin'))
Put $startup 3 2
$stamp=([uint64](Get-BootWord $startup 16) -shl 32) -bor [uint64](Get-BootWord $startup 15)
$boot=[datetime]::FromFileTimeUtc([long]$stamp)
$state=[pscustomobject]@{schema=1;driver_version='0.10.8.0';phase='pending';
    pending_attempt_id=(Get-BootId $unlock 4 5);arm_hex=(Get-BootId $unlock 6 7);baseline_sequence=1;
    armed_in_boot_utc=$boot.AddDays(-1).ToString('o');armed_utc=$boot.AddDays(-1).ToString('o');
    published_inf='oem900.inf';signed_image_sha256=(Get-Sha $script:installed);last_acknowledged=$null}
$anchor=New-BootWatchAnchor $startup $unlock $handoff $state $boot
$empty=[byte[]]::new(0)
Check (Test-BootWatchProof $startup $unlock $handoff $empty $anchor $state $boot).valid 'unchanged accepted proof remains valid'
$bad=[byte[]]$startup.Clone();Put $bad 6 1
Denied {New-BootWatchAnchor $bad $unlock $handoff $state $boot} 'startup trace loss before acknowledgement still refuses an anchor'
Put $bad 6 0;Put $bad 4 ((Get-BootWord $startup 5)+1)
Denied {New-BootWatchAnchor $bad $unlock $handoff $state $boot} 'incomplete startup counters cannot become accepted proof'
$overflow=[byte[]]$startup.Clone()
for($i=$anchor.count;$i -lt 64;$i++){
    $word=24+8*$i;[Array]::Clear($overflow,$word*4,32)
    Put $overflow $word 24;Put $overflow ($word+2) 4;Put $overflow ($word+3) 1
}
[Array]::Copy($overflow,96+32*63,$overflow,2144,32)
Put $overflow 4 280;Put $overflow 5 64;Put $overflow 6 216
Check (-not(Test-BootProof $overflow $unlock $handoff $state $boot).valid) 'strict startup admission continues to refuse overflow'
Check (Test-BootWatchProof $overflow $unlock $handoff $empty $anchor $state $boot).valid 'post-ack idle trace overflow preserves accepted proof'
foreach($word in (0..23|Where-Object {$_ -notin @(4,5,6)})){
    $bad=[byte[]]$overflow.Clone();Put $bad $word ((Get-BootWord $bad $word) -bxor 1)
    Check (-not(Test-BootWatchProof $bad $unlock $handoff $empty $anchor $state $boot).valid) ('watch rejects changed fixed header word '+$word)
}
foreach($word in @(24,25,26,27,28,29,30,31)){
    $bad=[byte[]]$overflow.Clone();Put $bad $word ((Get-BootWord $bad $word) -bxor 1)
    Check (-not(Test-BootWatchProof $bad $unlock $handoff $empty $anchor $state $boot).valid) ('watch rejects changed accepted event word '+$word)
}
foreach($pair in @(@(4,1),@(5,65),@(5,63),@(6,215))){
    $bad=[byte[]]$overflow.Clone();Put $bad $pair[0] $pair[1]
    Check (-not(Test-BootWatchProof $bad $unlock $handoff $empty $anchor $state $boot).valid) ('watch rejects inconsistent counter '+$pair[0]+'='+$pair[1])
}
foreach($word in @((24+8*$anchor.count),536)){
    $bad=[byte[]]$overflow.Clone();Put $bad $word 27
    Check (-not(Test-BootWatchProof $bad $unlock $handoff $empty $anchor $state $boot).valid) ('watch rejects release lifecycle event at '+$word)
    $bad=[byte[]]$overflow.Clone();Put $bad ($word+2) 5
    Check (-not(Test-BootWatchProof $bad $unlock $handoff $empty $anchor $state $boot).valid) ('watch rejects D3Final power transition at '+$word)
}
$bad=[byte[]]$unlock.Clone();$bad[100]=$bad[100] -bxor 1
Check (-not(Test-BootWatchProof $overflow $bad $handoff $empty $anchor $state $boot).valid) 'watch rejects changed unlock record'
$bad=[byte[]]$handoff.Clone();$bad[8500]=$bad[8500] -bxor 1
Check (-not(Test-BootWatchProof $overflow $unlock $bad $empty $anchor $state $boot).valid) 'watch rejects changed MSI image'
Check (-not(Test-BootWatchProof ([byte[]]::new(1)) $unlock $handoff $empty $anchor $state $boot).valid) 'watch rejects truncated current proof'
Check (-not(Test-BootWatchProof $overflow $unlock $handoff $empty $anchor $state $boot.AddMinutes(1)).valid) 'watch rejects a different boot'
$teardown=[byte[]]::new(4224);Put $teardown 0 1146376263;Put $teardown 1 1;Put $teardown 2 4224;Put $teardown 3 123
Check (Test-BootWatchProof $overflow $unlock $handoff $teardown $anchor $state $boot).valid 'historical other-attempt teardown is ignored'
Put $teardown 3 (Get-BootWord $unlock 4);Put $teardown 4 (Get-BootWord $unlock 5)
Check (-not(Test-BootWatchProof $overflow $unlock $handoff $teardown $anchor $state $boot).valid) 'same-attempt release cancels even after trace overflow'
Check (-not(Test-BootWatchProof $overflow $unlock $handoff ([byte[]]::new(1)) $anchor $state $boot).valid) 'malformed teardown cannot be ignored'
$inputCopy=[byte[]]$startup.Clone();$owned=New-BootWatchAnchor $inputCopy $unlock $handoff $state $boot;$inputCopy[96]=$inputCopy[96] -bxor 1
Check ($owned.startup[96] -eq $startup[96]) 'anchor owns independent byte copies'
$fixtures=Join-Path $PSScriptRoot 'fixtures'
$realBefore=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-startup-accepted.bin'))
$realAfter=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-startup-overflow.bin'))
$realUnlock=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-unlock.bin'))
$realHandoff=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-handoff.bin'))
$realTeardown=[IO.File]::ReadAllBytes((Join-Path $fixtures 'r3-historical-teardown.bin'))
$realState=[IO.File]::ReadAllText((Join-Path $fixtures 'r3-consumed-ticket.json'))|ConvertFrom-Json
$realStamp=([uint64](Get-BootWord $realBefore 16) -shl 32) -bor [uint64](Get-BootWord $realBefore 15)
$realBoot=[datetime]::FromFileTimeUtc([long]$realStamp)
$realAnchor=New-BootWatchAnchor $realBefore $realUnlock $realHandoff $realState $realBoot
Check (-not(Test-BootProof $realAfter $realUnlock $realHandoff $realState $realBoot).valid) 'real laptop overflow still refuses fresh startup admission'
Check (Test-BootWatchProof $realAfter $realUnlock $realHandoff $realTeardown $realAnchor $realState $realBoot).valid 'real laptop 280-event idle trace retains accepted sequence-18 proof'

$script:values=@{};$script:events=[Collections.Generic.List[string]]::new()
$script:currentStartup=$startup;$script:currentUnlock=$unlock;$script:currentHandoff=$handoff;$script:currentTeardown=$empty
function Get-OptionalRegistryValue([string]$Path,[string]$Name){
    switch($Name){
        'StartupLatest'{return ,$script:currentStartup}
        'UnlockRecord'{return ,$script:currentUnlock}
        'PciHandoffRecord'{return ,$script:currentHandoff}
        'PciTeardownRecord'{return ,$script:currentTeardown}
        'ImagePath'{return $script:installed}
        default{if($script:values.ContainsKey($Name)){return $script:values[$Name]};return $null}
    }
}
function Get-Dword([string]$Name){return [uint32]$script:values[$Name]}
function Set-Dword([string]$Name,[uint32]$Value){$script:values[$Name]=$Value;$script:events.Add('set:'+ $Name+'='+$Value)}
function Flush-ServiceKey {$script:events.Add('flush')}
function Set-Mode([int]$Mode){Set-Dword Mode $Mode;Flush-ServiceKey}
function New-ItemProperty {param($LiteralPath,$Name,$PropertyType,$Value,[switch]$Force)
    if($LiteralPath -ne $serviceKey -or $PropertyType -ne 'String'){throw 'REAL REGISTRY ACCESS FORBIDDEN'}
    if($script:statusWriteFails -and $Name -eq 'BootMonitorStatus'){throw 'MODEL_STATUS_WRITE_FAILURE'}
    $script:values[$Name]=$Value
}
function Get-ScheduledTask {param($TaskName,$ErrorAction) [pscustomobject]@{TaskName=$TaskName}}
function Disable-ScheduledTask {param($TaskName) $script:events.Add('task-disabled')}
function Invoke-BootLocked([scriptblock]$Body){&$Body}
function Assert-FullBootPolicy {}
function Assert-Bundle {$script:events.Add('bundle-checked')}
function Assert-BootInstalledImage {Assert-Bundle;return 'oem900.inf'}
function Get-BootUtc {return $boot}
function Get-BootUptimeMs {return [uint64]$script:up}
function Get-BootNvidiaHealth {
    return [pscustomobject]@{healthy=($script:problem -eq 0);problem=$script:problem;status='OK';
        node_status=8;service='nvlddmkm';query_error=$null}
}
function New-BootTicket([string]$Published,$Previous){
    $future=$state|ConvertTo-Json -Depth 6|ConvertFrom-Json
    $future.pending_attempt_id='1111222233334444';$future.armed_in_boot_utc=$boot.ToString('o')
    $future.last_acknowledged=$Previous;$future.baseline_sequence=2
    $script:values.AutoBootState=ConvertTo-Json -InputObject $future -Depth 8 -Compress
    $script:values.Mode=4;$script:renewals++;return $future
}
function Start-Sleep([int]$Seconds){
    if($Seconds -eq 2){$script:up+=30000;return}
    if($Seconds -ne 30){throw 'Unexpected sleep'}
    $script:watchTicks++
    if($script:watchTicks -gt 2){throw 'MODEL_WATCH_LIMIT'}
    if($script:watchTicks -eq 2){
        $script:ticketSurvived=($script:values.Mode -eq 4 -and $script:values.AutoBootEnabled -eq 1)
        $script:values.AutoBootEnabled=0;return
    }
    $script:currentStartup=$overflow
    switch($script:scenario){
        'reload' {$script:currentStartup=[byte[]]$overflow.Clone();Put $script:currentStartup 3 3}
        'code43' {$script:problem=43}
        'image' {[IO.File]::WriteAllBytes($script:installed,[byte[]](9,9,9))}
        'release' {$script:currentTeardown=$teardown}
    }
}
function Reset-Worker([string]$Scenario){
    $script:bootData=Join-Path $bootInstallRoot ('data-'+[guid]::NewGuid().ToString('N'))
    $script:RunDirectory=$script:bootData
    [IO.Directory]::CreateDirectory($script:bootData)|Out-Null
    $script:values=@{Mode=0;AutoBootEnabled=1;AutoBootState=(ConvertTo-Json -InputObject $state -Depth 8 -Compress)}
    $script:events.Clear();$script:up=200000;$script:problem=0;$script:renewals=0;$script:watchTicks=0
    $script:ticketSurvived=$false;$script:scenario=$Scenario;$script:statusWriteFails=$false
    $script:currentStartup=$startup;$script:currentUnlock=$unlock;$script:currentHandoff=$handoff;$script:currentTeardown=$empty
    [IO.File]::WriteAllBytes($script:installed,[byte[]](1,2,3,4))
}
Reset-Worker 'overflow'
$workerSucceeded=$true
try{Invoke-BootHealth}catch{$workerSucceeded=$false}
Check $workerSucceeded 'real worker accepts idle overflow without throwing'
Check ($script:renewals -eq 1 -and $script:ticketSurvived -and $script:watchTicks -eq 2) 'real worker keeps next ticket through idle trace overflow'
$heartbeat=$script:values.BootMonitorStatus|ConvertFrom-Json
Check ($heartbeat.phase -eq 'watching' -and $heartbeat.details.proof_valid -and $heartbeat.details.startup_dropped -eq 216) 'read-only status reports accepted boot and diagnostic drop count'
Check (-not $heartbeat.runtime_rate_measured) 'heartbeat never claims current tensor throughput was measured'
Check (@($script:events|Where-Object {$_ -eq 'bundle-checked'}).Count -eq 2) 'watch performs no recurring signature verification'
foreach($scenario in @('reload','code43','image','release')){
    Reset-Worker $scenario
    Denied {Invoke-BootHealth} ('real worker reports '+$scenario+' after renewal')
    Check ($script:values.Mode -eq 0 -and $script:values.AutoBootEnabled -eq 0) ('real worker cancels future ticket on '+$scenario)
    $disabled=$script:values.AutoBootState|ConvertFrom-Json
    Check ($disabled.phase -eq 'disabled' -and $null -ne $disabled.disabled_utc -and
        $disabled.disabled_details.phase -eq 'watch') ('fallback preserves UTC and sampled details for '+$scenario)
    if($scenario -eq 'reload'){Check ($disabled.disabled_details.proof_reason -like '*header*word 3*') 'reload fallback identifies changed native load sequence'}
    if($scenario -eq 'code43'){Check ($disabled.disabled_details.nvidia_problem -eq 43) 'Code 43 fallback retains the actual problem code'}
}
Reset-Worker 'overflow';$script:statusWriteFails=$true
Write-BootMonitorStatus 'watching' $boot $state ([pscustomobject]@{valid=$true;reason='model';sequence=2}) (Get-BootNvidiaHealth)
Check ($script:values.AutoBootEnabled -eq 1 -and $script:values.Mode -eq 0) 'diagnostic status write failure does not alter arming'
Check ($script:events.Count -eq 0) 'diagnostic heartbeat never flushes a hive or changes the native gate'
# Exercise the actual health getter over mocked PnP calls, including exception text.
$tokens=$null;$parseErrors=$null;$ast=[Management.Automation.Language.Parser]::ParseFile($PolicySource,[ref]$tokens,[ref]$parseErrors)
$getter=$ast.Find({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq 'Get-BootNvidiaHealth'},$true)
. ([scriptblock]::Create($getter.Extent.Text))
$gpu='MODEL-GPU';$script:queryError=$false;$script:problem=0;$script:node=8;$script:deviceService='nvlddmkm'
function Get-PnpDevice {param($InstanceId,$ErrorAction) if($InstanceId -ne 'MODEL-GPU'){throw 'REAL DEVICE QUERY FORBIDDEN'};[pscustomobject]@{Status='OK'}}
function Get-PnpDeviceProperty {param($InstanceId,$KeyName,$ErrorAction)
    if($InstanceId -ne 'MODEL-GPU'){throw 'REAL DEVICE QUERY FORBIDDEN'}
    if($script:queryError){throw 'MODEL_PNP_QUERY_FAILURE'}
    $data=switch($KeyName){'DEVPKEY_Device_ProblemCode'{$script:problem};'DEVPKEY_Device_DevNodeStatus'{$script:node};'DEVPKEY_Device_Service'{$script:deviceService};default{throw 'Unexpected property'}}
    return [pscustomobject]@{Data=$data}
}
$h=Get-BootNvidiaHealth
Check ($h.healthy -and $h.status -eq 'OK' -and $h.node_status -eq 8 -and $h.service -eq 'nvlddmkm') 'actual health getter retains successful sampled device fields'
$script:problem=43;$h=Get-BootNvidiaHealth
Check (-not $h.healthy -and $h.problem -eq 43) 'actual health getter preserves Code 43'
$script:problem=0;$script:node=0
Check (-not(Get-BootNvidiaHealth).healthy) 'actual health getter rejects unstarted devnode'
$script:node=8;$script:deviceService='other'
Check (-not(Get-BootNvidiaHealth).healthy) 'actual health getter rejects another bound service'
$script:queryError=$true;$h=Get-BootNvidiaHealth
Check (-not $h.healthy -and $h.query_error -eq 'MODEL_PNP_QUERY_FAILURE') 'actual health getter distinguishes query errors from problem code zero'
$details=New-BootFailureDetails 'watch' ([pscustomobject]@{valid=$false;reason='model proof';sequence=2;total=280;count=64;dropped=216}) $h
Check ($details.proof_reason -eq 'model proof' -and $details.nvidia_query_error -eq 'MODEL_PNP_QUERY_FAILURE' -and $details.startup_dropped -eq 216) 'failure details separate proof cause, PnP query error and telemetry counters'
Write-Output ('Boot watch model: '+$script:checks+' checks passed; no registry, task, device or power-setting access.')
