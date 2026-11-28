# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only regression: reads real hidden ProgramData, stops before any creation.
param([string]$PolicySource)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
if(-not $PolicySource){$PolicySource=Join-Path $root 'windows\boot_policy.ps1'}
$tokens=$null;$errors=$null
$ast=[Management.Automation.Language.Parser]::ParseFile($PolicySource,[ref]$tokens,[ref]$errors)
if($errors.Count){throw 'Policy syntax error'}
$function=$ast.Find({param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'New-BootInstallation'},$true)
$boundary='[IO.Directory]::CreateDirectory($bootInstallRoot,$acl)|Out-Null'
if(-not $function.Extent.Text.Contains($boundary)){throw 'Expected first creation boundary'}
. ([scriptblock]::Create($function.Extent.Text.Replace($boundary,"throw 'MODEL_FIRST_CREATE_BOUNDARY'")))
$bootTaskName='MODEL-NEVER-REGISTER'
$bootInstallRoot=Join-Path ([Environment]::GetFolderPath('CommonApplicationData')) 'MODEL-NEVER-CREATE'
$script:rootExists=$false;$script:taskExists=$false;$script:parentMode='real';$script:parentReads=0;$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw "FAIL: $Name"};$script:checks++;Write-Host "PASS: $Name"}
function Test-Path {param([string]$LiteralPath)
    if($LiteralPath -ne $bootInstallRoot){throw 'Unexpected path query'}
    return $script:rootExists
}
function Get-ScheduledTask {param($TaskName,$ErrorAction)
    if($TaskName -ne $bootTaskName){throw 'Unexpected task query'}
    if($script:taskExists){return [pscustomobject]@{TaskName=$TaskName}}
    return $null
}
function Get-Item {param([string]$LiteralPath,[switch]$Force)
    $script:parentReads++
    if($script:parentMode -eq 'reparse'){return [pscustomobject]@{Attributes=([IO.FileAttributes]::Directory -bor [IO.FileAttributes]::ReparsePoint)}}
    if($script:parentMode -eq 'denied'){throw [UnauthorizedAccessException]::new('MODEL_ACCESS_DENIED')}
    Microsoft.PowerShell.Management\Get-Item -LiteralPath $LiteralPath -Force:$Force -ErrorAction Stop
}
function Outcome {
    try{New-BootInstallation;return 'UNEXPECTED_RETURN'}catch{return $_.Exception.Message}
}
$attributes=[IO.File]::GetAttributes((Split-Path -Parent $bootInstallRoot))
Check ([bool]($attributes -band [IO.FileAttributes]::Hidden)) 'real ProgramData retains its normal Hidden attribute'
Check ((Outcome) -eq 'MODEL_FIRST_CREATE_BOUNDARY') 'real hidden ProgramData passes the production parent check before any creation'
$bootInstallRoot=Join-Path $root 'MODEL-NEVER-CREATE'
Check ((Outcome) -eq 'MODEL_FIRST_CREATE_BOUNDARY') 'a normal visible parent also reaches the protected creation boundary'
$script:parentMode='reparse'
Check ((Outcome) -like '*cannot be a reparse point*') 'forcing hidden-item visibility still refuses a reparse parent'
$script:parentMode='denied'
Check ((Outcome) -like '*MODEL_ACCESS_DENIED*') 'an access-denied parent still refuses before any directory creation'
$script:parentReads=0;$script:rootExists=$true
Check ((Outcome) -like '*directory already exists*') 'an existing enrollment root remains a refusal'
Check ($script:parentReads -eq 0) 'existing enrollment refusal does not inspect or change the parent'
$script:rootExists=$false;$script:taskExists=$true
Check ((Outcome) -like '*task name is already in use*') 'an existing monitor task remains a refusal'
Write-Host "Hidden-parent regression: $script:checks checks passed; no registry, task or protected directory write."
