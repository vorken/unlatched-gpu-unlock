# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Definitions only. Dot-sourcing this file performs no installation or arming.
function Invoke-ReviewedControl {
    param([string]$Controller,[string]$Action,[string]$RunDirectory,[string[]]$Extra=@())
    $arguments=@('-NoProfile','-ExecutionPolicy','Bypass','-File',$Controller,'-Action',$Action,'-RunDirectory',$RunDirectory)+$Extra
    $savedPreference=$ErrorActionPreference;$ErrorActionPreference='Continue'
    try{$output=& powershell.exe @arguments 2>&1;$code=$LASTEXITCODE}finally{$ErrorActionPreference=$savedPreference}
    $output|ForEach-Object {Write-Host $_}
    if($code -ne 0){throw "Controller action $Action failed ($code). Stop here."}
    $restart=($output|Out-String) -match 'Restart\s+required\.\s+Do\s+not\s+arm'
    return [pscustomobject]@{RestartRequired=$restart;Action=$Action}
}
function Save-ReplacementRebootRequirement {
    param([string]$RunDirectory,[string]$Action)
    New-Item -ItemType Directory -Path $RunDirectory -Force|Out-Null
    [ordered]@{action=$Action;requested_utc=[datetime]::UtcNow.ToString('o')}|ConvertTo-Json|
        Set-Content -LiteralPath (Join-Path $RunDirectory 'replacement-reboot-required.json') -Encoding UTF8
}
function ConvertTo-ReviewedUtc {
    param([object]$Value)
    # PowerShell 7 JSON dates are DateTime; 5.1 leaves the ISO text intact.
    if($Value -is [datetimeoffset]){return $Value.UtcDateTime}
    if($Value -is [datetime]){
        if($Value.Kind -eq [DateTimeKind]::Unspecified){throw 'Timestamp has no explicit timezone'}
        return $Value.ToUniversalTime()
    }
    if($Value -isnot [string] -or $Value -notmatch '^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d{1,7})?(?:Z|[+-]\d{2}:\d{2})$'){
        throw 'Expected an ISO timestamp with an explicit timezone'
    }
    return [datetimeoffset]::Parse($Value,[Globalization.CultureInfo]::InvariantCulture,[Globalization.DateTimeStyles]::None).UtcDateTime
}
function Test-ReviewedInertEvidence {
    param([byte[]]$Trace,[datetime]$Boot,[datetime]$Attempt,[datetime]$Now,$Install,$Pending)
    if($Trace.Length -ne 2176 -or [BitConverter]::ToUInt32($Trace,0) -ne 1347703623 -or
       [BitConverter]::ToUInt32($Trace,4) -ne 1 -or [BitConverter]::ToUInt32($Trace,8) -ne 2176 -or
       [BitConverter]::ToUInt32($Trace,12) -lt 1){throw 'Missing or invalid inert startup receipt'}
    if([BitConverter]::ToUInt32($Trace,80) -ne 0 -or [BitConverter]::ToUInt32($Trace,84) -ne 0){throw 'Latest startup receipt is not inert'}
    $nativeBoot=[datetime]::FromFileTimeUtc([long][BitConverter]::ToUInt64($Trace,60))
    $load=[datetime]::FromFileTimeUtc([long][BitConverter]::ToUInt64($Trace,52))
    if([math]::Abs(($nativeBoot-$Boot).TotalSeconds) -gt 5 -or $load -lt $Boot.AddSeconds(-5) -or
       $load -lt $Attempt.AddSeconds(-5) -or $load -gt $Now.AddSeconds(5)){throw 'Inert receipt is stale or belongs to another boot/install'}
    $installed=(ConvertTo-ReviewedUtc $Install.installed_utc)
    if($Install.reboot_required -and $Boot -le $installed){throw 'InstallInert requested a reboot. Stop; perform an unarmed restart separately, then repeat inert collection/readiness.'}
    if($null -ne $Pending -and $Boot -le (ConvertTo-ReviewedUtc $Pending.requested_utc)){
        throw 'Replacement requested a reboot. Stop; perform an unarmed restart separately, then repeat inert collection/readiness.'
    }
    return $true
}
function Assert-ReviewedEnrollmentReady {
    param([string]$RunDirectory)
    $install=([IO.File]::ReadAllText((Join-Path $RunDirectory 'inert-install.json')))|ConvertFrom-Json
    $pendingFile=Join-Path $RunDirectory 'replacement-reboot-required.json'
    $pending=$null
    if(Test-Path -LiteralPath $pendingFile){$pending=([IO.File]::ReadAllText($pendingFile))|ConvertFrom-Json}
    $before=Get-ChildItem -LiteralPath $RunDirectory -Directory -Filter 'before-install-*'|Sort-Object CreationTimeUtc|Select-Object -Last 1
    if(-not $before){throw 'Missing before-install evidence directory'}
    $boot=(Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime()
    $parameters=Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters' -ErrorAction Stop
    if($parameters.Mode -ne 0){throw 'Mode must be 0 before initial enrollment'}
    [void](Test-ReviewedInertEvidence $parameters.StartupLatest $boot $before.CreationTimeUtc ([datetime]::UtcNow) $install $pending)
    Write-Host 'PASS: fresh current-boot inert receipt and replacement reboot requirements. Check observed displays before EnableBoot.'
}
