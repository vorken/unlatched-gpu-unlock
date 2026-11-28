# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Reuse the controller's file-only boundary harness, then exercise its new
# dispatch/integration paths. The policy engine itself has separate tests.
# PS 5.1 nested script scope can lose the Utility module's script-exported
# Get-FileHash. Keep hashing real files using the same SHA256 primitive.
function global:Get-FileHash {
    param([Parameter(Position=0)][string]$Path,[string]$LiteralPath,[string]$Algorithm='SHA256')
    if($Algorithm -ne 'SHA256'){throw 'Only SHA256 is used by this file-only harness'}
    $file=if($LiteralPath){$LiteralPath}else{$Path}
    $stream=[IO.File]::OpenRead($file);$hash=[Security.Cryptography.SHA256]::Create()
    try {return [pscustomobject]@{Path=$file;Algorithm='SHA256';Hash=([BitConverter]::ToString($hash.ComputeHash($stream))).Replace('-','')}}
    finally {$stream.Dispose();$hash.Dispose()}
}
. (Join-Path $PSScriptRoot 'test_operator.ps1')
$dispatch=@'
function Invoke-BootLocked([scriptblock]$Operation){&$Operation}
function Enable-BootPolicy {$script:events.Add('AUTO_ENABLE')}
function Stop-BootEnrollment([string]$Reason){$script:events.Add('AUTO_DISABLE');$script:records['AutoBootEnabled']=[uint32]0;Set-Mode 0}
function Invoke-BootHealth {$script:events.Add('AUTO_HEALTH')}
function Reset-BootEnrollment {$script:events.Add('AUTO_RESET')}
function Invoke-ReplenishBudget {$script:events.Add('AUTO_REPLENISH')}
function Get-BootState {return [pscustomobject]@{phase='pending'}}
'@
$source=$source.Replace(". (Join-Path `$bundle 'BootPolicy.ps1')", ". (Join-Path `$bundle 'BootPolicy.ps1')`n"+$dispatch)
$scriptblock=[scriptblock]::Create($source)
$script:denyBundle=$false;$script:mockDeviceHealthy=$true;$script:mockMode=0;$script:mockSplitRecords=$false
$priorWindir=$env:windir;$env:windir=Join-Path $testRoot 'Windows'
try {
    foreach($case in @(@('EnableBoot','AUTO_ENABLE'),@('DisableBoot','AUTO_DISABLE'),@('BootHealth','AUTO_HEALTH'),@('ResetBoot','AUTO_RESET'),@('ReplenishBudget','AUTO_REPLENISH'))){
        Invoke-Model $case[0]
        Require ($script:events -contains $case[1]) 'Controller failed to dispatch the boot-policy action'
        Write-Host "PASS: boot dispatch $($case[0]) reaches the intended policy entry point"
    }
    Invoke-Model BootStatus
    Require ($script:events -contains 'verify') 'BootStatus bypassed signed verification'
    Write-Host 'PASS: boot dispatch BootStatus requires the signed bundle'
    foreach($actionName in @('Disarm','Remove')){
        $script:records['AutoBootEnabled']=[uint32]1
        Invoke-Model $actionName
        Require (($script:events -contains 'AUTO_DISABLE') -and $script:mockMode -eq 0) 'Recovery left automatic renewal enabled'
        Write-Host "PASS: boot dispatch $actionName disables enrollment before ordinary recovery"
    }
    $script:records['AutoBootEnabled']=[uint32]1
    Invoke-Model Arm 'DisableBoot before making a manual one-shot arm'
    Require (-not ($script:events -contains 'mode=4')) 'Manual Arm raced active enrollment'
    Write-Host 'PASS: boot dispatch manual Arm cannot race automatic enrollment'
    Invoke-Model InstallInert 'DisableBoot before installing inert'
    Require (-not ($script:events -contains 'mode=4')) 'InstallInert raced active enrollment'
    Write-Host 'PASS: boot dispatch InstallInert requires automatic enrollment disabled'
} finally {$env:windir=$priorWindir}
