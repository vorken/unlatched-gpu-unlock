# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$SourceRoot)
# Real saved records; every registry/task/power boundary is replaced.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
if(-not $SourceRoot){$SourceRoot=$root}
. (Join-Path $SourceRoot 'windows\boot_policy.ps1')
$origin=Join-Path $validation 'host'
$script:startup=[IO.File]::ReadAllBytes((Join-Path $origin 'startup-retry.bin'))
$script:unlock=[IO.File]::ReadAllBytes((Join-Path $origin 'unlock-retry.bin'))
$script:handoff=[IO.File]::ReadAllBytes((Join-Path $origin 'handoff-retry.bin'))
$bootFile=([uint64](Get-BootWord $script:startup 16) -shl 32) -bor [uint64](Get-BootWord $script:startup 15)
$boot=[datetime]::FromFileTimeUtc([long]$bootFile)
$state=[pscustomobject]@{schema=2;pending_attempt_id=(Get-BootId $script:unlock 4 5);arm_hex=(Get-BootId $script:unlock 6 7);
    retry_max=5;retry_used=5;retry_last_boot_filetime=$bootFile;baseline_sequence=0}
$serviceKey='MODEL';$statusKeys=@('FIRST','SECOND');$script:receipts=@{};$script:checks=0;$script:inject=$false
$model=Join-Path $validation ('presign-model-'+[guid]::NewGuid().ToString('N'));$bootData=$model
function Check([bool]$Value,[string]$Name){if(-not $Value){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
function Terminal($Proof){return $null -ne $Proof.PSObject.Properties['terminal'] -and $Proof.terminal}
function Denied([scriptblock]$Operation,[string]$Name){$denied=$false;try{&$Operation|Out-Null}catch{$denied=$true};Check $denied $Name}
function Get-OptionalRegistryValue([string]$Key,[string]$Name){
    if($Key -eq 'MODEL' -and $Name -eq 'StartupLatest'){return ,$script:startup}
    if($Key -in @('FIRST','SECOND')){
        if($Name -eq 'PciTeardownRecord'){if($script:receipts.ContainsKey($Key)){return ,$script:receipts[$Key]};return $null}
        if($Key -eq 'SECOND'){return $null}
        if($Name -eq 'UnlockRecord'){return ,$script:unlock}
        if($Name -eq 'PciHandoffRecord'){return ,$script:handoff}
    }
    throw 'LIVE REGISTRY ACCESS FORBIDDEN'
}
function Put([byte[]]$Data,[int]$Word,[uint32]$Value){[BitConverter]::GetBytes($Value).CopyTo($Data,$Word*4)}
$receipt=[byte[]]::new(20);Put $receipt 0 1146376263;Put $receipt 1 1;Put $receipt 2 4224
Put $receipt 3 (Get-BootWord $script:unlock 4);Put $receipt 4 (Get-BootWord $script:unlock 5)
function Write-BootFile([string]$Path,$Value){
    if(-not $Path.StartsWith($model)){throw 'REAL FILE WRITE FORBIDDEN'}
    [IO.File]::WriteAllText($Path,($Value|ConvertTo-Json))
    if($script:inject){$script:receipts['SECOND']=$receipt}
}
Check (Read-BootProof $state $boot).valid 'baseline native retry proof is valid'
$script:receipts['FIRST']=$receipt;$proof=Read-BootProof $state $boot
Check (-not $proof.valid -and (Terminal $proof)) 'pre-ack matching release cancels valid first-scope proof'
$script:receipts.Clear();$script:receipts['SECOND']=$receipt;$proof=Read-BootProof $state $boot
Check (-not $proof.valid -and (Terminal $proof)) 'pre-ack matching release in other alias cannot be hidden'
$history=[byte[]]$receipt.Clone();Put $history 3 ((Get-BootWord $history 3) -bxor 1);$script:receipts['SECOND']=$history
Check (Read-BootProof $state $boot).valid 'historical different-attempt release does not cancel current proof'
$script:receipts['SECOND']=$receipt
Check (-not (Read-BootProof $state $boot).valid) 'truncated matching release remains fail-closed'
$state.retry_last_boot_filetime=$bootFile-1000000000L;$proof=Read-BootProof $state $boot
Check (-not $proof.valid -and -not (Terminal $proof)) 'previous-boot receipt does not cancel a retry awaiting delayed Fill'
$state.retry_last_boot_filetime=$bootFile;$script:receipts.Clear()
$original=$script:startup;$changed=[byte[]]$original.Clone();$count=Get-BootWord $changed 5
if($count -ge 64){throw 'Fixture has no lifecycle append slot'}
Put $changed (24+8*$count) 27;Put $changed 4 ($count+1);Put $changed 5 ($count+1)
[Array]::Copy($changed,96+32*$count,$changed,2144,32);$script:startup=$changed
$proof=Test-BootProof $changed $script:unlock $script:handoff $state $boot
Check (-not $proof.valid -and (Terminal $proof)) 'saved release lifecycle is rejected before creating an anchor'
$script:startup=$original;[IO.Directory]::CreateDirectory($model)|Out-Null
$folder=Save-BootPolicyEvidence $state $boot
Check (Test-Path -LiteralPath (Join-Path $folder 'StartupLatest.bin')) 'unreleased proof can be saved normally'
$script:inject=$true
Denied {Save-BootPolicyEvidence $state $boot} 'release appearing during evidence copy prevents acknowledgement'
$script:inject=$false
Denied {Save-BootPolicyEvidence $state $boot} 'pre-existing release prevents evidence save'
$script:receipts.Clear()
$bundle='C:\MODEL\outside';$bootPayload='C:\MODEL\protected';$RunDirectory=$bootData
function Assert-FullBootPolicy {throw 'LIVE POWER QUERY FORBIDDEN'}
$outside=$false;try{Invoke-ReplenishBudget}catch{$outside=$_.Exception.Message -eq 'Manual budget task is outside its protected installation'}
Check $outside 'manual SYSTEM action refuses an unprotected invocation before machine queries'
function Get-Dword([string]$Name){if($Name -ne 'AutoBootEnabled'){throw 'LIVE READ FORBIDDEN'};return 0}
function Get-BootUptimeMs {return [uint64]200000}
$script:firstWrite=''
function Set-Dword([string]$Name,[uint32]$Value){$script:firstWrite=$Name+'='+$Value;throw 'MODEL_CAPTURE_FIRST_WRITE'}
try{New-FiveBootTicket 'oem900.inf' $null -ResumeDisabled|Out-Null}catch{}
Check ($script:firstWrite -eq 'AutoBootEnabled=0') 'manual resume first disables old session rather than briefly enabling it'
Write-Output ('Pre-sign review: '+$script:checks+' checks passed; no live registry/task/power operation.')
