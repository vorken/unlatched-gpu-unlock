# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Exercise only the production collector function against event/path models.
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$output=Join-Path $validation 'boot-diagnostics-model'
New-Item -ItemType Directory -Path $output -Force|Out-Null
$tokens=$null;$parseErrors=$null
$ast=[Management.Automation.Language.Parser]::ParseFile((Join-Path $root 'windows\unlock_attempt_control.ps1'),[ref]$tokens,[ref]$parseErrors)
if($parseErrors.Count){throw 'Controller parse errors'}
$functionAst=$ast.Find({param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Save-BootDiagnostics'},$true)
. ([scriptblock]::Create($functionAst.Extent.Text))
$script:queries=[Collections.Generic.List[string]]::new()
$script:diagnosticMode='good';$since=[DateTime]::UtcNow.AddMinutes(-5)
function Test-Path {param($LiteralPath) return $false} # Do not enumerate real dump folders.
function Get-WinEvent {param($LogName,$FilterXPath,$MaxEvents,$ErrorAction)
    if($MaxEvents -ne 512 -or $FilterXPath -notlike '*@SystemTime*Z*'){throw 'Invalid event query'}
    $script:queries.Add($LogName)
    if($script:diagnosticMode -eq 'missing'){throw 'MODEL_CHANNEL_UNAVAILABLE'}
    $time=if($script:diagnosticMode -eq 'bad-time'){$since.AddHours(-1)}else{$since.AddMinutes(1)}
    $event=[pscustomobject]@{Id=1001;ProviderName='model';LevelDisplayName='Information';RecordId=1;Message='model dump request';Xml="<Event><System><TimeCreated SystemTime='$($time.ToString('o'))'/></System></Event>"}
    $event|Add-Member ScriptMethod ToXml {return $this.Xml}
    return $event
}
foreach($mode in @('good','bad-time','missing')){
    $script:diagnosticMode=$mode;$dir=Join-Path $output $mode
    New-Item -ItemType Directory -Path $dir -Force|Out-Null
    Save-BootDiagnostics $dir $since
    $index=Get-Content -LiteralPath (Join-Path $dir 'event-index.json') -Raw|ConvertFrom-Json
    if(@($index.logs).Count -ne 7){throw 'Diagnostic channel count mismatch'}
    if($mode -eq 'good'){
        if(@($index.logs|Where-Object {$_.count -ne 1 -or $_.error}).Count){throw 'Good events rejected'}
        $rows=@(Get-Content -LiteralPath (Join-Path $dir 'pnp-driver-watchdog-events.json') -Raw|ConvertFrom-Json)
        if($rows.Count -ne 1 -or -not $rows[0].xml -or $rows[0].utc -notlike '*Z'){throw 'XML/UTC evidence lost'}
        Write-Host 'PASS: boot diagnostics captures all seven channels through bounded UTC XPath and preserves raw XML'
    }else{
        if(@($index.logs|Where-Object {$_.count -ne 0 -or -not $_.error}).Count){throw 'Bad/missing event query accepted'}
        Write-Host "PASS: boot diagnostics preserves index errors for $mode without failing collection"
    }
}
if(-not $script:queries.Contains('Microsoft-Windows-Kernel-PnP/Device Management') -or
   -not $script:queries.Contains('Microsoft-Windows-WerKernel/Operational')){throw 'Critical failure channel missing'}
