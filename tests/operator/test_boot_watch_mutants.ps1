# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Offline safety probes of the production watch; never run a controller action.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$source=[IO.File]::ReadAllText((Join-Path $root 'windows\boot_policy.ps1'))
$folder=Join-Path $validation ('watch-mutants-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($folder)|Out-Null
Copy-Item -LiteralPath (Join-Path $root 'windows\boot_retry.ps1') -Destination (Join-Path $folder 'BootRetry.ps1')
$mutants=@(
    @{name='strict-startup-reused';from='$proof=Read-BootWatchProof $state $boot $anchor';to='$proof=Read-BootProof $state $boot';expected='real worker accepts idle overflow without throwing'},
    @{name='identity-ignored';from='if($word -notin @(4,5,6) -and';to='if($false -and $word -notin @(4,5,6) -and';expected='watch rejects changed fixed header word 0'},
    @{name='prefix-ignored';from='if($Startup[$i] -ne $Anchor.startup[$i]){throw ''Accepted startup event changed''}';to='if($false -and $Startup[$i] -ne $Anchor.startup[$i]){throw ''Accepted startup event changed''}';expected='watch rejects changed accepted event word 24'},
    @{name='unlock-ignored';from='if([Convert]::ToBase64String($Unlock) -cne';to='if($false -and [Convert]::ToBase64String($Unlock) -cne';expected='watch rejects changed unlock record'},
    @{name='handoff-ignored';from='if([Convert]::ToBase64String($Handoff) -cne';to='if($false -and [Convert]::ToBase64String($Handoff) -cne';expected='watch rejects changed MSI image'},
    @{name='release-ignored';from='if((Get-BootId $Teardown 3 4) -ceq';to='if($false -and (Get-BootId $Teardown 3 4) -ceq';expected='same-attempt release cancels even after trace overflow'},
    @{name='image-ignored';from="throw 'Watch installed or payload image changed'";to='return';expected='real worker reports image after renewal'},
    @{name='lifecycle-ignored';from='function Test-BootIdleEvent([byte[]]$Startup,[int]$Word) {';to='function Test-BootIdleEvent([byte[]]$Startup,[int]$Word) { return $true;';expected='watch rejects release lifecycle event at'}
)
foreach($mutant in $mutants){
    if(($source.Split(@($mutant.from),[StringSplitOptions]::None).Length-1) -ne 1){throw ('Mutant target changed: '+$mutant.name)}
    $path=Join-Path $folder ($mutant.name+'.ps1')
    [IO.File]::WriteAllText($path,$source.Replace($mutant.from,$mutant.to))
    $saved=$ErrorActionPreference;$ErrorActionPreference='Continue'
    $output=& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'test_boot_watch.ps1') -PolicySource $path 2>&1
    $code=$LASTEXITCODE;$ErrorActionPreference=$saved
    $text=$output|Out-String
    [IO.File]::WriteAllText((Join-Path $folder ($mutant.name+'.log')),$text)
    if($code -eq 0 -or $text -notmatch [regex]::Escape($mutant.expected)){throw ('Watch mutant not rejected at expected regression: '+$mutant.name)}
    Write-Output ('PASS: watch mutant rejected: '+$mutant.name)
}
