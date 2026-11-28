# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
$ErrorActionPreference='Stop'
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$policy=[IO.File]::ReadAllText((Join-Path $root 'windows\boot_policy.ps1')).Replace("`r`n","`n")
$retry=[IO.File]::ReadAllText((Join-Path $root 'windows\boot_retry.ps1')).Replace("`r`n","`n")
$folder=Join-Path $validation ('boot-policy-mutants-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($folder)|Out-Null
$mutants=@(
    @{name='unpaired-renewal';from='if($ProofValid -and $Healthy -and $Stable';to='if($Healthy -and $Stable';expected='healthy NVIDIA alone cannot renew'},
    @{name='ignored-code43';from="if(`$Problem -ne 0){return 'disable'}";to="if(`$false){return 'disable'}";expected='Code 43 always disables'},
    @{name='premature-activation';module=$true;from='    Write-RetryJournal (New-RetryJournal';to='    Set-Mode 4; Write-RetryJournal (New-RetryJournal';expected='durable retry journal and state precede activation'},
    @{name='unconsumed-ticket';from="if(`$state.schema -ne 2 -and (Get-Dword Mode) -ne 0){throw 'This boot did not consume its Fill ticket'}";to="if(`$false){throw 'This boot did not consume its Fill ticket'}";expected='unconsumed ticket is refused before reading success proof'},
    @{name='uncleared-ticket';module=$true;from="    Set-Dword AutoBootEnabled 0;Flush-ServiceKey`n    Set-Mode 0";to="    Set-Mode 0";expected='previous Mode 4 is durably cleared'},
    @{name='unbounded-watch';from="if(-not `$health.healthy -or -not `$proof.valid){throw 'NVIDIA health or same-boot evidence was lost after acknowledgement'}";to="if(`$false){throw 'NVIDIA health or same-boot evidence was lost after acknowledgement'}";expected='late-failure watch cancels promptly'}
)
foreach($mutant in $mutants){
    $source=if($mutant.module){$retry}else{$policy}
    $caseFolder=Join-Path $folder $mutant.name;[IO.Directory]::CreateDirectory($caseFolder)|Out-Null
    $moduleText=if($mutant.module){$retry.Replace($mutant.from,$mutant.to)}else{$retry}
    [IO.File]::WriteAllText((Join-Path $caseFolder 'BootRetry.ps1'),$moduleText)
    if(-not $source.Contains($mutant.from)){throw 'Mutant target changed'}
    $path=Join-Path $caseFolder 'BootPolicy.ps1'
    [IO.File]::WriteAllText($path,$(if($mutant.module){$policy}else{$source.Replace($mutant.from,$mutant.to)}))
    $savedPreference=$ErrorActionPreference;$ErrorActionPreference='Continue'
    $text=& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'test_boot_policy.ps1') -PolicySource $path 2>&1
    $code=$LASTEXITCODE;$ErrorActionPreference=$savedPreference
    [IO.File]::WriteAllText((Join-Path $folder ($mutant.name+'.log')),($text|Out-String))
    if($code -eq 0 -or ($text|Out-String) -notmatch [regex]::Escape($mutant.expected)){throw "Mutant not rejected at expected guard: $($mutant.name)"}
    Write-Output "PASS: boot policy mutant rejected: $($mutant.name)"
}
