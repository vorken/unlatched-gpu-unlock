# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$PolicySource)
# File-only tests. All registry, task, PnP, clock and installation boundaries
# below are replaced before invoking any policy operation.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
if(-not $PolicySource){$PolicySource=Join-Path $root 'windows\boot_policy.ps1'}
. $PolicySource
$modelRoot=Join-Path $validation ('boot-policy-model-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($modelRoot)|Out-Null
$bootInstallRoot=Join-Path $modelRoot 'installed';$bootPayload=Join-Path $bootInstallRoot 'payload';$bootData=Join-Path $bootInstallRoot 'data'
$bundle=$bootPayload;$RunDirectory=$bootData;$serviceKey='Registry::MODEL';$publishedFile=Join-Path $modelRoot 'published-inf.txt'
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw "FAIL: $Name"};$script:checks++;Write-Output "PASS: $Name"}
function Denied([scriptblock]$Operation,[string]$Name){$denied=$false;try{&$Operation|Out-Null}catch{$denied=$true;$script:lastDenial=$_.Exception.Message};Check $denied $Name}
function Put([byte[]]$Bytes,[int]$Index,[uint32]$Value){[BitConverter]::GetBytes($Value).CopyTo($Bytes,$Index*4)}
$startup=[IO.File]::ReadAllBytes((Join-Path $validation 'host\startup-auto.bin'))
$unlock=[IO.File]::ReadAllBytes((Join-Path $validation 'host\unlock-auto.bin'))
$handoff=[IO.File]::ReadAllBytes((Join-Path $validation 'host\handoff-auto.bin'))
$statusKeys=@('Registry::MODELSTATUS')
# Native synthetic proof; model this as sequence 2 following an initial inert sequence 1.
Put $startup 3 2
$bootFile=([uint64](Get-BootWord $startup 16) -shl 32) -bor [uint64](Get-BootWord $startup 15)
$fixtureBoot=[datetime]::FromFileTimeUtc([long]$bootFile)
$state=[pscustomobject]@{schema=1;driver_version='0.10.8.0';phase='pending';pending_attempt_id=(Get-BootId $unlock 4 5);arm_hex=(Get-BootId $unlock 6 7);
    baseline_sequence=((Get-BootWord $startup 3)-1);armed_in_boot_utc=$fixtureBoot.AddDays(-1).ToString('o');published_inf='oem900.inf'}
Check (Test-BootProof $startup $unlock $handoff $state $fixtureBoot).valid 'native automatic engine and MSI pair with shutdown admission is accepted'
foreach($word in @(0,1,2,3,4,5,6,7,9,10,11,12,15,16,17,19,20,21,22,27,28,31,33,35,36)){
    $bad=[byte[]]$unlock.Clone();Put $bad $word ((Get-BootWord $bad $word) -bxor 1)
    Check (-not (Test-BootProof $startup $bad $handoff $state $fixtureBoot).valid) "unlock guard rejects changed word $word"
}
foreach($word in @(0,1,2,3,6,15,16,17,19,20,21)){
    $bad=[byte[]]$startup.Clone();Put $bad $word ((Get-BootWord $bad $word) -bxor 1)
    if($word -eq 3){Put $bad $word $state.baseline_sequence}
    # The low FILETIME word changing by one tick is below the intentional 5s tolerance.
    if($word -eq 15){Put $bad $word ((Get-BootWord $startup $word)+100000000)}
    Check (-not (Test-BootProof $bad $unlock $handoff $state $fixtureBoot).valid) "startup guard rejects changed word $word"
}
foreach($word in @(0,1,2,3,4,5,6,7,8,9,12,13,18,19,20)){
    $bad=[byte[]]$handoff.Clone();Put $bad $word ((Get-BootWord $bad $word) -bxor 1)
    # Both 2 and 3 are valid outcomes; substitute explicit failure instead.
    if($word -eq 9){Put $bad $word 4}
    Check (-not (Test-BootProof $startup $unlock $bad $state $fixtureBoot).valid) "MSI guard rejects changed word $word"
}
$bad=[byte[]]$handoff.Clone();$offset=Get-BootWord $bad 12;$bad[8320+$offset+4]=$bad[8320+$offset+4] -bxor 1
Check (-not (Test-BootProof $startup $unlock $bad $state $fixtureBoot).valid) 'MSI image payload mismatch cannot renew a ticket'
Check (-not (Test-BootProof $startup $unlock $handoff $state $fixtureBoot.AddMinutes(1)).valid) 'old attempt in a later healthy boot cannot renew'
Check (-not (Test-BootProof ([byte[]]::new(1)) $unlock $handoff $state $fixtureBoot).valid) 'truncated startup record cannot renew'
Check ((Get-BootDecision $true $true 0 61 60 180000) -eq 'renew') 'paired healthy boot renews only after stable minute and three-minute uptime'
Check ((Get-BootDecision $true $true 43 61 60 180000) -eq 'disable') 'Code 43 always disables renewal'
Check ((Get-BootDecision $false $true 0 61 60 180000) -eq 'wait') 'healthy NVIDIA alone cannot renew an unpaired attempt'
Check ((Get-BootDecision $true $false 0 61 60 180000) -eq 'wait') 'engine success alone cannot renew an unstarted NVIDIA device'
Check ((Get-BootDecision $true $true 0 61 59 180000) -eq 'wait') 'short healthy interval cannot renew'
Check ((Get-BootDecision $true $true 0 61 60 179999) -eq 'wait') 'future ticket is not minted inside native early-entry window'
Check ((Get-BootDecision $false $false 0 300 0 180000) -eq 'disable') 'unavailable status eventually disables instead of retrying each boot'
Check ((Get-BootDecision $true $true 0 300 60 400000) -eq 'disable') 'deadline takes precedence over a late healthy result'

function Model-Acl([string]$Sddl){$a=[Security.AccessControl.DirectorySecurity]::new();$a.SetSecurityDescriptorSddlForm($Sddl);return $a}
$secureAcl=Model-Acl 'O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)'
Check (Test-BootRootAcl $secureAcl ([IO.FileAttributes]::Directory)) 'protected SYSTEM and Administrators owner and ACL are accepted'
Check (-not (Test-BootRootAcl (Model-Acl 'O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)') ([IO.FileAttributes]::Directory))) 'extra user write access rejects the protected installation'
Check (-not (Test-BootRootAcl (Model-Acl 'O:S-1-5-21-1-2-3-1001G:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)') ([IO.FileAttributes]::Directory))) 'user-owned pre-created directory cannot become a SYSTEM payload'
Check (-not (Test-BootRootAcl (Model-Acl 'O:BAG:BAD:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)') ([IO.FileAttributes]::Directory))) 'inherited mutable root ACL cannot be used'
Check (-not (Test-BootRootAcl $secureAcl ([IO.FileAttributes]::ReparsePoint))) 'junction or reparse point cannot be used as protected root'
$secureFileApi=@([IO.FileStream].GetConstructors()|Where-Object {$p=$_.GetParameters();$p.Count -eq 7 -and $p[2].ParameterType.Name -eq 'FileSystemRights' -and $p[6].ParameterType.Name -eq 'FileSecurity'})
Check ($secureFileApi.Count -ge 1) 'Windows PowerShell runtime supplies exclusive file creation with final security descriptor'
$secureDirectoryApi=@([IO.Directory].GetMethods()|Where-Object {$p=$_.GetParameters();$_.Name -eq 'CreateDirectory' -and $p.Count -eq 2 -and $p[1].ParameterType.Name -eq 'DirectorySecurity'})
Check ($secureDirectoryApi.Count -ge 1) 'Windows PowerShell runtime supplies atomic directory creation with security descriptor'

$script:fixtureStartup=[byte[]]$startup.Clone();$script:fixtureUnlock=[byte[]]$unlock.Clone();$script:fixtureHandoff=[byte[]]$handoff.Clone()
$script:values=@{};$script:events=[Collections.Generic.List[string]]::new()
$script:failAt='';$script:up=200000;$script:clockBoot=$fixtureBoot
function Get-Dword([string]$Name){if($script:values.ContainsKey($Name)){return [uint32]$script:values[$Name]};throw "Missing $Name"}
function Set-Dword([string]$Name,[uint32]$Value){$script:events.Add("set:$Name=$Value");if($script:failAt -eq $Name){throw 'MODEL_WRITE_FAILURE'};$script:values[$Name]=$Value}
function Flush-ServiceKey {$script:events.Add('flush');if($script:failAt -eq 'flush'){throw 'MODEL_FLUSH_FAILURE'}}
function Set-Mode([int]$Value){Set-Dword Mode $Value;Flush-ServiceKey}
function Get-OptionalRegistryValue([string]$LiteralPath,[string]$Name){
    if($Name -eq 'StartupLatest'){return ,$script:fixtureStartup}
    if($Name -eq 'UnlockRecord'){return ,$script:fixtureUnlock}
    if($Name -eq 'PciHandoffRecord'){return ,$script:fixtureHandoff}
    if($script:values.ContainsKey($Name)){return $script:values[$Name]}
    return $null
}
function New-ItemProperty {param($LiteralPath,$Name,$PropertyType,$Value,[switch]$Force)
    if($LiteralPath -ne 'Registry::MODEL' -or $PropertyType -notin @('String','Binary')){throw 'REAL REGISTRY ACCESS FORBIDDEN'}
    if($script:failAt -eq $Name){throw 'MODEL_WRITE_FAILURE'}
    $script:values[$Name]=$Value;$script:events.Add($(if($Name -eq 'BootRetryJournal'){'journal'}else{'state'}))
}
function Get-BootUtc {return $script:clockBoot}
function Get-BootUptimeMs {return [uint64]$script:up}
function Get-Sha([string]$Path){return ('a'*64)}
function Initialize-Marker([string]$Id,[string]$Arm){$script:events.Add('marker');if($script:failAt -eq 'marker'){throw 'MODEL_MARKER_FAILURE'};return @{flushed_to_disk=$true}}
function Get-ScheduledTask {param($TaskName,$ErrorAction);return [pscustomobject]@{TaskName=$TaskName}}
function Disable-ScheduledTask {param($TaskName);$script:events.Add('task-disabled')}
function Invoke-BootLocked([scriptblock]$Operation){&$Operation}
function Reset-Model {
    $script:watchSleeps=0;$script:proofReads=0
    $script:values=@{Mode=0;AutoBootEnabled=1};$script:events.Clear();$script:failAt='';$script:up=200000
    $script:clockBoot=$fixtureBoot
}
[IO.Directory]::CreateDirectory($bootData)|Out-Null
Reset-Model
$proofFolder=Save-BootPolicyEvidence $state $fixtureBoot
Check (([IO.File]::ReadAllBytes((Join-Path $proofFolder 'UnlockRecord.bin'))).Length -eq 5068) 'acknowledgement preserves the paired raw unlock record before renewal'
Check ((Test-Path -LiteralPath (Join-Path $proofFolder 'StartupLatest.bin')) -and (Test-Path -LiteralPath (Join-Path $proofFolder 'PciHandoffRecord.bin'))) 'startup and handoff proof are retained with the acknowledgement'
$minted=New-BootTicket 'oem900.inf' $null
$mintedJournal=[byte[]]$script:values.BootRetryJournal.Clone()
Check ($script:values.Mode -eq 4 -and $minted.phase -eq 'pending' -and $script:values.AttemptPolicy -eq 4 -and $minted.retry_remaining -eq 5) 'minted ticket uses strict policy 4 with five attempts and ends with Mode 4'
Check ($script:events.IndexOf('journal') -lt $script:events.IndexOf('set:Mode=4') -and $script:events.IndexOf('state') -lt $script:events.IndexOf('set:Mode=4')) 'durable retry journal and state precede activation'
Check ($script:events[$script:events.Count-1] -eq 'flush') 'activation is flushed as final persistence operation'
Check (Test-Path -LiteralPath (Join-Path $bootData ("retry-session-$($minted.retry_session_id).json"))) 'ticket identity is preserved in separate evidence file'
foreach($failure in @('BootRetryJournal','AttemptPolicy','AttemptLo','AttemptHi','ArmLo','ArmHi')){
    Reset-Model;$script:failAt=$failure
    Denied {New-BootTicket 'oem900.inf' $null} "ticket failure at $failure is reported"
    Check ($script:values.Mode -eq 0) "ticket failure at $failure leaves Mode 0"
}
Reset-Model;$script:up=179999
Denied {New-BootTicket 'oem900.inf' $null} 'same-boot runtime exclusion is enforced at the minting boundary'
Check (-not ($script:events -contains 'set:Mode=4')) 'early mint rejection never activates a ticket'
Reset-Model;$script:values.AutoBootEnabled=0
Denied {New-BootTicket 'oem900.inf' $null} 'disabled enrollment cannot mint a new ticket'
Reset-Model;$script:values.AutoBootState=ConvertTo-Json -InputObject $minted -Compress;$script:values.BootRetryJournal=$mintedJournal
Stop-BootEnrollment 'model Code 43'
Check ($script:values.AutoBootEnabled -eq 0 -and $script:values.Mode -eq 0) 'fallback disables native gate and leaves the next boot inert'
Check ($script:events.IndexOf('set:AutoBootEnabled=0') -lt $script:events.IndexOf('set:Mode=0')) 'fallback disables native gate before any optional cleanup'
Check ($script:events -contains 'task-disabled') 'fallback disables future monitor starts without removing evidence'
Reset-Model;$script:values.AutoBootState='invalid'
Stop-BootEnrollment 'corrupt state'
Check ($script:values.AutoBootEnabled -eq 0 -and $script:values.Mode -eq 0) 'corrupt audit state cannot prevent durable disarming'

# Run the real worker with file/clock/device/task boundaries mocked. After
# renewal, simulate Code 43 in this boot and verify cancellation of that ticket.
function Assert-FullBootPolicy {$script:events.Add('full-boot-checked')}
function Assert-Bundle {$script:events.Add('bundle-checked')}
function Assert-BootInstalledImage {Assert-Bundle;return 'oem900.inf'}
function Assert-BootWatchImage([string]$ExpectedSha){$script:events.Add('watch-image-checked')}
$script:proofValid=$true;$script:healthProblem=0;$script:renewed=$false
function Read-BootProof($State,[datetime]$BootUtc){$script:proofReads++;return [pscustomobject]@{valid=$script:proofValid;reason='model';sequence=99}}
function Get-BootNvidiaHealth {return [pscustomobject]@{healthy=($script:healthProblem -eq 0);problem=$script:healthProblem}}
function Start-Sleep([int]$Seconds){
    if($Seconds -eq 2){$script:up+=30000}else{$script:watchSleeps++;if($script:watchSleeps -gt 2){throw 'MODEL_WATCH_LIMIT'};$script:healthProblem=43}
}
Reset-Model
$script:values.AutoBootState=ConvertTo-Json -InputObject $state -Compress
Denied {Invoke-BootHealth} 'worker reports a later NVIDIA failure after initially renewing'
Check (($script:events -contains 'set:Mode=4') -and $script:values.Mode -eq 0 -and $script:values.AutoBootEnabled -eq 0) 'startup renewal followed by Code 43 cancels the next boot ticket'
Check ($script:watchSleeps -eq 1) 'late-failure watch cancels promptly without an unbounded model loop'
Check (@($script:events|Where-Object {$_ -eq 'bundle-checked'}).Count -eq 2) 'signatures are checked at startup and before renewal, never in the background watch'
Reset-Model;$script:proofValid=$false;$script:healthProblem=0
$script:values.AutoBootState=ConvertTo-Json -InputObject $state -Compress
Denied {Invoke-BootHealth} 'stale or incomplete startup proof reaches bounded fallback'
Check (-not ($script:events -contains 'set:Mode=4') -and $script:values.Mode -eq 0) 'no current proof means no automatic rearm even with healthy NVIDIA'
Reset-Model;$script:values.AutoBootState=ConvertTo-Json -InputObject $minted -Compress;$script:values.BootRetryJournal=$mintedJournal
Invoke-BootHealth
Check (-not ($script:events -contains 'set:Mode=4')) 'second invocation in the ticket-arming boot cannot create another ticket'
Reset-Model;$script:proofValid=$true;$script:healthProblem=0;$script:values.Mode=4
$unconsumedState=($state|ConvertTo-Json|ConvertFrom-Json);$unconsumedState.pending_attempt_id='1111222233334444'
$script:values.AutoBootState=ConvertTo-Json -InputObject $unconsumedState -Compress
Denied {Invoke-BootHealth} 'unconsumed previous-boot ticket refuses startup renewal'
Check ($script:proofReads -eq 0) 'unconsumed ticket is refused before reading success proof'
Check (-not ($script:events -contains 'set:Mode=4')) 'unconsumed ticket never reaches mint before fallback'
Reset-Model;$script:values.Mode=4;$script:failAt='BootRetryJournal'
Denied {New-BootTicket 'oem900.inf' $null} 'mint clears a previously active ticket before failing preparation'
Check ($script:values.Mode -eq 0 -and $script:events[0] -eq 'set:AutoBootEnabled=0' -and $script:events[1] -eq 'flush') 'previous Mode 4 is durably cleared before touching marker or identity'
# Corrupt, absent or duplicated native shutdown evidence never authorizes renewal.
$shutdownWord=-1
for($i=0;$i -lt (Get-BootWord $startup 5);$i++){if((Get-BootWord $startup (24+8*$i)) -eq 58){$shutdownWord=24+8*$i}}
Check ($shutdownWord -ge 24) 'native fixture includes the read-only shutdown decision'
foreach($change in @(0,1,2,3,4,5)){
    $bad=[byte[]]$startup.Clone();Put $bad ($shutdownWord+$change) ((Get-BootWord $bad ($shutdownWord+$change)) -bxor 1)
    if($change -in @(2,3)){Put $bad ($shutdownWord+2) 0;Put $bad ($shutdownWord+3) 0}
    Check (-not(Test-BootProof $bad $unlock $handoff $state $fixtureBoot).valid) "shutdown admission rejects corrupted field $change"
}
Write-Output "Boot policy model: $script:checks checks passed; no registry, task, driver or device access."
