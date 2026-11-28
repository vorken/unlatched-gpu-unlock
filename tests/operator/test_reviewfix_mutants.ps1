# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only probes of the two reproduced review findings.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$folder=Join-Path $validation ('reviewfix-mutants-'+[guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($folder)|Out-Null
Copy-Item -LiteralPath (Join-Path $root 'windows\boot_retry.ps1') -Destination (Join-Path $folder 'BootRetry.ps1')
$cases=@(
    @{name='scope-release-bypassed';file='boot_policy.ps1';arg='-PolicySource';case='Teardown';
      from='if($null -ne $receipt -and $receipt.Length -ge 20 -and';to='if($false -and $null -ne $receipt -and $receipt.Length -ge 20 -and';
      expected='matching release in second scope cannot be hidden by valid first scope'},
    @{name='viewer-details-lost';file='show_unlock_status.ps1';arg='-ViewerSource';case='Viewer';
      from='failure_details=(Get-StatusField $state disabled_details)';to='failure_details=$null';
      expected='viewer preserves recorded proof failure details'}
)
foreach($case in $cases){
    $source=[IO.File]::ReadAllText((Join-Path $root ('windows\'+$case.file)))
    if(($source.Split(@($case.from),[StringSplitOptions]::None).Length-1) -ne 1){throw 'Review mutant target changed'}
    $path=Join-Path $folder ($case.name+'.ps1')
    [IO.File]::WriteAllText($path,$source.Replace($case.from,$case.to))
    $saved=$ErrorActionPreference;$ErrorActionPreference='Continue'
    $output=& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'test_reviewfix.ps1') $case.arg $path -Case $case.case 2>&1
    $code=$LASTEXITCODE;$ErrorActionPreference=$saved;$text=$output|Out-String
    [IO.File]::WriteAllText((Join-Path $folder ($case.name+'.log')),$text)
    if($code -eq 0 -or $text -notmatch [regex]::Escape($case.expected)){throw ('Review mutant escaped: '+$case.name)}
    Write-Output ('PASS: review mutant rejected: '+$case.name)
}
