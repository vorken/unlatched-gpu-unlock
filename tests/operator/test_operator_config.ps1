# SPDX-License-Identifier: GPL-2.0-only
# Explicit configuration tests. No actual controller or machine action runs.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$source=[IO.File]::ReadAllText((Join-Path $root 'windows\unlock_attempt_control.ps1'))
$source=$source.Replace('$bundle = $PSScriptRoot', '$bundle = ''C:\MODEL-DO-NOT-WRITE''')
$block=[scriptblock]::Create($source)
$script:checks=0
function Check([bool]$Value,[string]$Name){if(-not $Value){throw "FAIL: $Name"};$script:checks++;Write-Host "PASS: $Name"}
function Rejected([scriptblock]$Operation,[string]$Expected,[string]$Name){
    $message='';try{&$Operation|Out-Null}catch{$message=$_.Exception.Message}
    Check ($message -like $Expected) $Name
}
Rejected {&$block -Action Stage} 'Pass the exact supported NVIDIA*' 'default run path resolves before missing-target refusal without a machine action'
Rejected {&$block -Action Collect -RunDirectory 'C:\MODEL-DO-NOT-WRITE' -GpuInstanceId 'PCI\VEN_1002&DEV_MODEL\MODEL'} 'Pass the exact supported NVIDIA*' 'an AMD target is rejected at argument admission'
Rejected {&$block -Action Arm -RunDirectory 'C:\MODEL-DO-NOT-WRITE' -GpuInstanceId 'PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL"INJECT'} 'Pass the exact supported NVIDIA*' 'quoted target input cannot enter a SYSTEM task argument'
Rejected {&$block -Action Verify -RunDirectory 'C:\MODEL-DO-NOT-WRITE'} 'Pass the exact trusted certificate*' 'missing signer refuses before signature or trust queries'
Rejected {&$block -Action Verify -RunDirectory 'C:\MODEL-DO-NOT-WRITE' -SignerThumbprint 'any-signer'} 'Pass the exact trusted certificate*' 'malformed signer cannot widen trust'
. (Join-Path $root 'windows\boot_policy.ps1')
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY'
$thumb='1'*40 # Synthetic signer input, never an actual certificate.
$bootPayload='C:\MODEL-PAYLOAD';$bootData='C:\MODEL-DATA'
$arguments=Get-BootTaskArguments
Check ($arguments.Contains('-GpuInstanceId "'+$gpu+'"')) 'protected worker receives the exact chosen GPU instance'
Check ($arguments.Contains('-SignerThumbprint "'+$thumb+'"')) 'protected worker receives the exact chosen signer'
Check (-not $arguments.Contains('$gpu') -and -not $arguments.Contains('$thumb')) 'task arguments contain values rather than unexpanded variable text'
$task=[pscustomobject]@{TaskPath='\';Principal=[pscustomobject]@{UserId='SYSTEM'};
    Actions=@([pscustomobject]@{Execute=(Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe');Arguments=$arguments})}
Assert-BootTaskIdentity $task
Check $true 'recovery accepts only the exact parameterized worker action'
$task.Actions[0].Arguments+=' -Changed'
Rejected {Assert-BootTaskIdentity $task} 'Unexpected boot-task action' 'recovery refuses a changed worker action'
$arguments=Get-ReplenishTaskArguments
Check ($arguments.Contains('-GpuInstanceId "'+$gpu+'"')) 'manual protected worker receives the exact chosen GPU'
Check ($arguments.Contains('-SignerThumbprint "'+$thumb+'"')) 'manual protected worker receives the exact chosen signer'
$task=[pscustomobject]@{TaskPath='\';Principal=[pscustomobject]@{UserId='SYSTEM'};Triggers=@();
    Actions=@([pscustomobject]@{Execute=(Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe');Arguments=$arguments})}
Assert-ReplenishTaskIdentity $task
Check $true 'recovery accepts the exact parameterized manual action'
$task.Actions[0].Arguments+=' -Changed'
Rejected {Assert-ReplenishTaskIdentity $task} '*Unexpected manual replenishment task identity/action/trigger*' 'manual recovery refuses a changed protected action'
$task.Actions[0].Arguments=$arguments;$task.Triggers=@('MODEL_TRIGGER')
Rejected {Assert-ReplenishTaskIdentity $task} '*trigger*' 'manual task identity refuses any trigger'
Write-Host "Operator configuration model: $script:checks checks passed; no registry, task, certificate or GPU access."
