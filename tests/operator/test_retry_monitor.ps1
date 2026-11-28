# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Actual worker, with all machine/I/O/clock boundaries replaced.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
. (Join-Path $root 'windows\boot_policy.ps1')
$bundle='C:\MODEL\payload';$bootPayload=$bundle;$bootData='C:\MODEL\data';$RunDirectory=$bootData
$script:checks=0;$script:boot=[datetime]::Parse('2026-11-28T00:00:00Z').ToUniversalTime()
function Check([bool]$Value,[string]$Name){if(-not $Value){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
function Denied([scriptblock]$Operation,[string]$Name){$denied=$false;try{&$Operation|Out-Null}catch{$denied=$true};Check $denied $Name}
function Reset-Model([int]$Used) {
    $script:state=[pscustomobject]@{schema=2;phase='pending';pending_attempt_id='1111222233334444';arm_hex='01dd7ec3ed58d6f4';
        retry_session_id='1111222233334445';retry_max=5;retry_used=$Used;retry_remaining=5-$Used;armed_in_boot_utc=$script:boot.AddHours(-1).ToString('o')}
    $script:values=@{Mode=0;AutoBootEnabled=1};$script:up=200000;$script:healthy=$true;$script:problem=0;$script:valid=$false;$script:terminal=$false
    $script:phase='';$script:stops=0;$script:mints=0;$script:proofReads=0;$script:files=0;$script:signatures=0;$script:watchSleeps=0
    $script:slowFill=$false
}
function Get-BootState {return $script:state}
function Get-BootUtc {return $script:boot}
function Get-BootUptimeMs {return [uint64]$script:up}
function Get-Dword([string]$Name){return [uint32]$script:values[$Name]}
function Assert-FullBootPolicy {}
function Assert-Bundle {$script:signatures++}
function Assert-BootInstalledImage {Assert-Bundle;return 'oem900.inf'}
function Assert-BootWatchImage([string]$ExpectedSha) {}
function Read-BootProof($State,[datetime]$BootUtc){$script:proofReads++;return [pscustomobject]@{valid=$script:valid;reason='MODEL_UNCONFIRMED';sequence=21;terminal=$script:terminal}}
function Get-BootNvidiaHealth {return [pscustomobject]@{healthy=$script:healthy;problem=$script:problem;status='MODEL';query_error=$null}}
function Start-Sleep([int]$Seconds){
    if($Seconds -eq 2){$script:up+=60000;if($script:slowFill){$script:state.retry_used=1;$script:state.retry_remaining=4;$script:valid=$true;$script:slowFill=$false}}
    elseif($Seconds -eq 30){$script:watchSleeps++;$script:values.AutoBootEnabled=0}
    else{throw 'UNEXPECTED_SLEEP'}
    if($script:proofReads -gt 20){throw 'MODEL_LOOP_LIMIT'}
}
function Invoke-BootLocked([scriptblock]$Operation){&$Operation}
function Stop-BootEnrollment([string]$Reason,$Details=$null){$script:stops++;$script:values.AutoBootEnabled=0;$script:values.Mode=0}
function Write-BootMonitorStatus([string]$Phase,[datetime]$BootUtc,$State,$Proof,$Health,[string]$Reason=''){$script:phase=$Phase}
function Write-BootFile([string]$Path,$Value){if(-not $Path.StartsWith($bootData)){throw 'REAL FILE WRITE FORBIDDEN'};$script:files++}
function Save-BootPolicyEvidence($State,[datetime]$BootUtc){return 'C:\MODEL\proof'}
function Read-BootWatchAnchor($Folder,$State,[datetime]$BootUtc){return [pscustomobject]@{sequence=21}}
function Get-Sha([string]$Path){return ('a'*64)}
function New-BootTicket([string]$Published,$Previous){$script:mints++;$script:state.retry_used=0;$script:state.retry_remaining=5;$script:values.Mode=4}
foreach($used in @(1,4)){
    Reset-Model $used;Invoke-BootHealth
    Check ($script:phase -eq 'retry_pending' -and $script:stops -eq 0) ('healthy unconfirmed attempt '+$used+' retains bounded retry')
    Check ($script:values.AutoBootEnabled -eq 1 -and $script:values.Mode -eq 0 -and $script:mints -eq 0) 'unconfirmed monitor neither disables retry nor fabricates successful renewal'
    Check ($script:files -eq 1 -and $script:proofReads -le 7) 'retry-pending decision is bounded and writes diagnostic evidence only'
}
Reset-Model 5
Denied {Invoke-BootHealth} 'fifth unconfirmed attempt reaches fallback'
Check ($script:stops -eq 1 -and $script:values.AutoBootEnabled -eq 0 -and $script:values.Mode -eq 0) 'exhaustion leaves next boot inert'
Reset-Model 0
Denied {Invoke-BootHealth} 'no consumed Fill receipt does not mint retries after the startup deadline'
Reset-Model 1;$script:healthy=$false;$script:problem=43
Denied {Invoke-BootHealth} 'Code 43 disables despite remaining retries'
Check ($script:proofReads -eq 1 -and $script:stops -eq 1) 'confirmed NVIDIA failure is immediate'
Reset-Model 1;$script:terminal=$true
Denied {Invoke-BootHealth} 'explicit current-attempt failure disables despite retry allowance'
Check ($script:proofReads -eq 1 -and $script:stops -eq 1) 'explicit token or engine failure is immediate'
Reset-Model 5;$script:valid=$true
Invoke-BootHealth
Check ($script:mints -eq 1 -and $script:state.retry_remaining -eq 5 -and $script:values.Mode -eq 4) 'healthy fifth attempt replenishes a complete five-attempt future session'
Check ($script:phase -eq 'watching' -and $script:signatures -eq 2 -and $script:watchSleeps -eq 1) 'healthy renewal enters watch without signature checks every cycle'
Reset-Model 1;$script:values.AutoBootEnabled=0
Invoke-BootHealth
Check ($script:proofReads -eq 0 -and $script:mints -eq 0) 'explicitly disabled enrollment cannot restart itself'
Reset-Model 0;$script:slowFill=$true
Invoke-BootHealth
Check ($script:mints -eq 1 -and $script:phase -eq 'watching') 'delayed first Fill can become valid inside the startup review window'
Write-Output ('Retry monitor models: '+$script:checks+' passed; no actual registry/task/device/file operation.')
