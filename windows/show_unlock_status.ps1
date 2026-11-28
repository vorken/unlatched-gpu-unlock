# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) 2026 Unlatched contributors
# Modified 2026-11-27: reviewfix1 retains separate fallback proof/NVIDIA diagnostics.
# User-session viewer; never imported by a SYSTEM process.
[CmdletBinding()]
param([switch]$Window,[switch]$Json,[switch]$NoLog)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Get-StatusField($Object,[string]$Name,$Default=$null){
    if($null -eq $Object){return $Default}
    if($Object -is [Collections.IDictionary]){
        if($Object.Contains($Name)){return $Object[$Name]};return $Default
    }
    $property=$Object.PSObject.Properties[$Name]
    if($null -eq $property){return $Default};return $property.Value
}
function ConvertTo-StatusUtc($Value){
    if($Value -is [datetimeoffset]){return $Value.UtcDateTime}
    if($Value -is [datetime]){
        if($Value.Kind -eq [DateTimeKind]::Unspecified){throw 'Status timestamp has no timezone'}
        return $Value.ToUniversalTime()
    }
    if($Value -isnot [string] -or $Value -notmatch '^\d{4}-\d\d-\d\dT.*(?:Z|[+-]\d\d:\d\d)$'){throw 'Status timestamp is not explicit ISO UTC/offset text'}
    return [datetimeoffset]::Parse($Value,[cultureinfo]::InvariantCulture,[Globalization.DateTimeStyles]::None).UtcDateTime
}
function Test-StatusBoot($Value,[datetime]$BootUtc){
    try{return [math]::Abs(((ConvertTo-StatusUtc $Value)-$BootUtc).TotalSeconds) -le 5}catch{return $false}
}
function Get-UnlockStatusModel($Values,[datetime]$BootUtc,[datetime]$NowUtc){
    $mode=Get-StatusField $Values Mode;$enabled=Get-StatusField $Values AutoBootEnabled
    $state=$null;$heartbeat=$null;$errors=@()
    foreach($name in @('AutoBootState','BootMonitorStatus')){
        $raw=Get-StatusField $Values $name
        if($null -eq $raw){continue}
        try{
            if($raw -isnot [string]){throw 'Expected registry string'}
            $parsed=$raw|ConvertFrom-Json
            if($name -eq 'AutoBootState'){$state=$parsed}else{$heartbeat=$parsed}
        }catch{$errors+=@($name+': '+$_.Exception.Message)}
    }
    $stateValid=(Get-StatusField $state schema) -in @(1,2) -and (Get-StatusField $state driver_version) -eq '0.10.8.0' -and
        (Get-StatusField $state phase) -in @('pending','disabled') -and
        (Get-StatusField $state pending_attempt_id '') -cmatch '^[0-9a-f]{16}$'
    $ack=Get-StatusField $state last_acknowledged
    $ackId=[string](Get-StatusField $ack attempt_id '')
    $ackSequence=Get-StatusField $ack startup_sequence 0
    $ackCurrent=$stateValid -and $ackId -cmatch '^[0-9a-f]{16}$' -and $ackSequence -gt 0 -and
        (Test-StatusBoot (Get-StatusField $ack boot_utc) $BootUtc)
    $fresh=$false;$age=$null;$details=Get-StatusField $heartbeat details
    try{
        $age=($NowUtc-(ConvertTo-StatusUtc (Get-StatusField $heartbeat sampled_utc))).TotalSeconds
        $fresh=(Get-StatusField $heartbeat schema) -eq 1 -and (Get-StatusField $heartbeat monitor_revision) -in @(4,5) -and
            $age -ge -5 -and $age -le 90 -and (Test-StatusBoot (Get-StatusField $heartbeat boot_utc) $BootUtc)
    }catch{}
    $paired=$ackCurrent -and (Get-StatusField $heartbeat acknowledged_attempt '') -ceq $ackId -and
        (Get-StatusField $details startup_sequence 0) -eq $ackSequence
    $healthy=$enabled -eq 1 -and $mode -eq 4 -and (Get-StatusField $state phase) -eq 'pending' -and
        $fresh -and $paired -and (Get-StatusField $heartbeat phase) -eq 'watching' -and
        (Get-StatusField $details proof_valid $false) -eq $true -and
        (Get-StatusField $details nvidia_healthy $false) -eq $true -and
        (Get-StatusField $details nvidia_problem -1) -eq 0
    $future=$stateValid -and $mode -eq 4 -and $enabled -eq 1 -and (Get-StatusField $state phase) -eq 'pending' -and
        (Test-StatusBoot (Get-StatusField $state armed_in_boot_utc) $BootUtc)
    $retryBudget=Get-StatusField $heartbeat retry_budget
    $retryRemaining=$null
    if($fresh -and (Get-StatusField $retryBudget max) -eq 5){$retryRemaining=Get-StatusField $retryBudget remaining}
    $retryPending=$stateValid -and $enabled -eq 1 -and $fresh -and $retryRemaining -gt 0 -and
        (Get-StatusField $heartbeat phase) -eq 'retry_pending'
    if($retryPending){$future=$true}
    $level='unknown';$title='Boot unlock not confirmed' 
    if($ackCurrent){
        $level='attention';$title='Boot unlock acknowledged; monitor status unavailable or stale'
        if($enabled -eq 0 -or (Get-StatusField $state phase) -eq 'disabled'){$title='Boot unlock acknowledged; automatic mode is OFF'}
        elseif($healthy -and $future){$level='confirmed';$title='Boot unlock confirmed; monitor healthy'}
    }elseif($enabled -eq 1){$level='waiting';$title='Waiting for matching-boot unlock acknowledgement'}
    elseif($enabled -eq 0){$title='Automatic unlock is OFF; no matching-boot acknowledgement'}
    if($retryPending -and -not $ackCurrent){$level='attention';$title='Boot unlock unconfirmed; bounded retry available at next full boot'}
    if($errors.Count){$level='unknown';$title='Unlock status could not be verified';$healthy=$false;$future=$false}
    return [pscustomobject][ordered]@{schema=1;sampled_utc=$NowUtc.ToUniversalTime().ToString('o');
        boot_utc=$BootUtc.ToUniversalTime().ToString('o');level=$level;title=$title;
        boot_unlock_acknowledged=$ackCurrent;acknowledged_attempt=$ackId;startup_sequence=$ackSequence;
        monitor_sample_fresh=$fresh;monitor_healthy=$healthy;monitor_age_seconds=$age;
        nvidia_problem_at_monitor_sample=(Get-StatusField $details nvidia_problem);
        retry_attempts_remaining_at_monitor_sample=$retryRemaining;retry_pending=$retryPending;next_full_boot_ticket_present=$future;mode=$mode;auto_boot_enabled=$enabled;
        disabled_reason=(Get-StatusField $state disabled_reason '');
        disabled_utc=(Get-StatusField $state disabled_utc);failure_details=(Get-StatusField $state disabled_details);
        runtime_tensor_rate_verified=$false;
        limitation='Boot confirmation and sampled driver health; current tensor throughput is not measured. D3cold, sleep or hibernation can erase the unlock.';
        errors=$errors}
}
function Read-UnlockStatusValues {
    $key=Get-Item -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters' -ErrorAction Stop
    try{
        $values=@{}
        foreach($name in @('Mode','AutoBootEnabled','AutoBootState','BootMonitorStatus')){$values[$name]=$key.GetValue($name)}
        return $values
    }finally{$key.Close()}
}
function Format-UnlockStatus($Status){
    $lines=@('Unlatched GPU unlock', $Status.title, '',
      ('Boot unlock acknowledged: '+$Status.boot_unlock_acknowledged),
      ('Monitor healthy (sample <=90 seconds): '+$Status.monitor_healthy),
      ('Next full boot ticket present: '+$Status.next_full_boot_ticket_present),
      ('Retry attempts left at latest monitor sample: '+(Get-StatusField $Status retry_attempts_remaining_at_monitor_sample)),
      ('NVIDIA problem at monitor sample: '+$Status.nvidia_problem_at_monitor_sample),
      ('Boot UTC: '+$Status.boot_utc),('Checked UTC: '+$Status.sampled_utc),
      ('Fallback reason: '+$Status.disabled_reason))
    $failure=Get-StatusField $Status failure_details
    if($null -ne $failure){
        $lines+=@(('Recorded proof failure: '+(Get-StatusField $failure proof_reason '')),
            ('Recorded NVIDIA problem at fallback: '+(Get-StatusField $failure nvidia_problem)))
    }
    $lines+=@('', 'Current tensor throughput: not measured by this status check.',
      'Sleep, hibernation or D3cold can erase the unlock. A rate test is needed to prove current throughput.')
    return $lines
}

# Main: registry + OS boot-time reads only. No GPU query, MMA, controller, task,
# registry write, ACL adjustment, installation, signing, power change or reboot.
try{
    $boot=(Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime.ToUniversalTime()
    $status=Get-UnlockStatusModel (Read-UnlockStatusValues) $boot ([datetime]::UtcNow)
}catch{
    $status=[pscustomobject]@{schema=1;sampled_utc=[datetime]::UtcNow.ToString('o');boot_utc='unknown';level='unknown';
        title='Unlock status could not be read';boot_unlock_acknowledged=$false;monitor_healthy=$false;
        next_full_boot_ticket_present=$false;nvidia_problem_at_monitor_sample=$null;disabled_reason=$_.Exception.Message;
        runtime_tensor_rate_verified=$false}
}
$lines=Format-UnlockStatus $status
$logPath=$null
if(-not $NoLog){
    try{
        if(-not $env:LOCALAPPDATA){throw 'LOCALAPPDATA unavailable'}
        $logs=Join-Path $env:LOCALAPPDATA 'Unlatched\Status'
        [IO.Directory]::CreateDirectory($logs)|Out-Null
        $stem='status-'+[datetime]::Now.ToString('yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
        $logPath=Join-Path $logs ($stem+'.txt')
        [IO.File]::WriteAllLines($logPath,[string[]]$lines,[Text.UTF8Encoding]::new($false))
        [IO.File]::WriteAllText((Join-Path $logs ($stem+'.json')),(ConvertTo-Json -InputObject $status -Depth 6),[Text.UTF8Encoding]::new($false))
    }catch{Write-Warning ('User status log could not be saved: '+$_.Exception.Message)}
}
if($Json){ConvertTo-Json -InputObject $status -Depth 6}else{$lines|ForEach-Object {Write-Host $_};if($logPath){Write-Host ('Log: '+$logPath)}}
if($Window -and -not $Json){$null=Read-Host 'Press Enter to close'}
