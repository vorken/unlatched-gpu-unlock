# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Added 2026-11-28. Definitions only; GUR5 binary journal shared with pnp_retry.h.
function Get-RetryChecksum([byte[]]$Bytes) {
    if($null -eq $Bytes -or $Bytes.Length -ne 64){throw 'Retry journal size'}
    [uint32]$sum=1196773941 # 0x47555235
    for($i=0;$i -lt 15;$i++){
        $rot=(([uint64]$sum -shl 5) -bor ([uint64]$sum -shr 27)) -band 4294967295L
        $sum=[uint32]($rot -bxor [BitConverter]::ToUInt32($Bytes,$i*4))
    }
    return $sum
}
function Read-RetryJournal([byte[]]$Bytes) {
    if($null -eq $Bytes -or $Bytes.Length -ne 64){throw 'Missing or invalid five-attempt journal'}
    $w=@(for($i=0;$i -lt 16;$i++){[BitConverter]::ToUInt32($Bytes,$i*4)})
    $session=([uint64]$w[5] -shl 32) -bor [uint64]$w[4]
    $arm=([uint64]$w[7] -shl 32) -bor [uint64]$w[6]
    $boot=([uint64]$w[10] -shl 32) -bor [uint64]$w[9]
    $id=([uint64]$w[12] -shl 32) -bor [uint64]$w[11]
    if($w[0] -ne 894588231 -or $w[1] -ne 1 -or $w[2] -ne 64 -or $w[3] -ne 5 -or
       $w[8] -gt 5 -or -not $session -or -not $arm -or $w[13] -or $w[14] -or $w[15] -ne (Get-RetryChecksum $Bytes)){
        throw 'Invalid five-attempt journal header/checksum'
    }
    if(($w[8] -eq 0 -and ($boot -or $id)) -or
       ($w[8] -gt 0 -and ($boot -le $arm -or -not $id -or $id -ne ($session -bxor [uint64]$w[8])))){
        throw 'Invalid five-attempt journal identity'
    }
    $expected=if($w[8]){$id}else{$session -bxor [uint64]1}
    return [pscustomobject]@{schema=1;max=5;used=[int]$w[8];remaining=5-[int]$w[8];session_id=('{0:x16}' -f $session);
        arm_hex=('{0:x16}' -f $arm);attempt_id=('{0:x16}' -f $expected);last_boot_filetime=$boot;bytes=$Bytes}
}
function New-RetryJournal([uint32]$Lo,[uint32]$Hi,[uint32]$ArmLo,[uint32]$ArmHi) {
    $bytes=[byte[]]::new(64)
    [uint32[]]$words=@(894588231,1,64,5,$Lo,$Hi,$ArmLo,$ArmHi,0,0,0,0,0,0,0,0)
    for($i=0;$i -lt 16;$i++){[BitConverter]::GetBytes($words[$i]).CopyTo($bytes,$i*4)}
    [BitConverter]::GetBytes([uint32](Get-RetryChecksum $bytes)).CopyTo($bytes,60)
    [void](Read-RetryJournal $bytes)
    return ,$bytes
}
function Write-RetryJournal([byte[]]$Bytes) {
    [void](Read-RetryJournal $Bytes)
    New-ItemProperty -LiteralPath $serviceKey -Name BootRetryJournal -PropertyType Binary -Value $Bytes -Force | Out-Null
    Flush-ServiceKey
    [byte[]]$check=Get-OptionalRegistryValue $serviceKey BootRetryJournal
    if($null -eq $check -or [Convert]::ToBase64String($check) -cne [Convert]::ToBase64String($Bytes)){throw 'Retry journal readback failed'}
}
function Add-RetryState($State) {
    if($State.schema -ne 2){return $State}
    $journal=Read-RetryJournal (Get-OptionalRegistryValue $serviceKey BootRetryJournal)
    if($State.retry_session_id -cne $journal.session_id -or $State.arm_hex -cne $journal.arm_hex -or $State.retry_max -ne 5){throw 'Enrollment and retry journal differ'}
    $State.pending_attempt_id=$journal.attempt_id
    foreach($pair in @(@('retry_used',$journal.used),@('retry_remaining',$journal.remaining),@('retry_last_boot_filetime',$journal.last_boot_filetime))){
        $State|Add-Member NoteProperty $pair[0] $pair[1] -Force
    }
    return $State
}
function New-FiveBootTicket([string]$Published,$Previous,[switch]$ResumeDisabled) {
    $enabled=Get-Dword AutoBootEnabled
    if($enabled -ne 1 -and -not ($ResumeDisabled -and $enabled -eq 0)){throw 'Enrollment disabled'}
    if((Get-BootUptimeMs) -lt 180000){throw 'Wait until three minutes after kernel startup before replenishing'}
    # Durably block admission while replacing a prior partly-spent session.
    Set-Dword AutoBootEnabled 0;Flush-ServiceKey
    Set-Mode 0
    $nonce=[byte[]]::new(8);$rng=[Security.Cryptography.RandomNumberGenerator]::Create()
    try{do{$rng.GetBytes($nonce);$lo=[BitConverter]::ToUInt32($nonce,0);$hi=[BitConverter]::ToUInt32($nonce,4)}while($hi -eq 0 -and $lo -le 5)}finally{$rng.Dispose()}
    $armed=[datetime]::UtcNow;$filetime=$armed.ToFileTimeUtc()
    $armLo=[uint32]($filetime -band 4294967295L);$armHi=[uint32](($filetime -shr 32) -band 4294967295L)
    $seed=([uint64]$hi -shl 32) -bor [uint64]$lo
    $id='{0:x16}' -f ($seed -bxor [uint64]1);$session='{0:x16}' -f $seed;$hex='{0:x8}{1:x8}' -f $armHi,$armLo
    Set-Dword AttemptPolicy 4;Set-Dword AttemptLo $lo;Set-Dword AttemptHi $hi;Set-Dword ArmLo $armLo;Set-Dword ArmHi $armHi
    Write-RetryJournal (New-RetryJournal $lo $hi $armLo $armHi)
    foreach($pair in @(@('AttemptPolicy',4),@('AttemptLo',$lo),@('AttemptHi',$hi),@('ArmLo',$armLo),@('ArmHi',$armHi))){
        if((Get-Dword $pair[0]) -ne $pair[1]){throw 'Retry identity readback failed'}
    }
    [byte[]]$startup=Get-OptionalRegistryValue $serviceKey StartupLatest
    if($null -eq $startup -or $startup.Length -ne 2176){throw 'Missing current startup trace'}
    $state=[ordered]@{schema=2;driver_version='0.10.8.0';phase='pending';pending_attempt_id=$id;retry_session_id=$session;retry_max=5;
        arm_hex=$hex;armed_utc=$armed.ToString('o');armed_in_boot_utc=(Get-BootUtc).ToString('o');baseline_sequence=(Get-BootWord $startup 3);
        published_inf=$Published;signed_image_sha256=(Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys'));last_acknowledged=$Previous}
    Write-BootFile (Join-Path $bootData ("retry-session-$session.json")) @{schema=1;session_id=$session;first_attempt_id=$id;max_attempts=5;policy=4;armed_utc=$state.armed_utc}
    Write-BootState $state
    # Used=0 cannot enter with Mode=0, even if a crash lands between these gates.
    Set-Dword AutoBootEnabled 1;Flush-ServiceKey
    Set-Mode 4
    return Get-BootState
}
function Invoke-ReplenishBudget {
    $authorized=$false
    try {
        if([IO.Path]::GetFullPath($bundle) -ine [IO.Path]::GetFullPath($bootPayload) -or
           [IO.Path]::GetFullPath($RunDirectory) -ine [IO.Path]::GetFullPath($bootData)){throw 'Manual budget task is outside its protected installation'}
        Assert-FullBootPolicy
        if((Get-BootUptimeMs) -lt 180000){throw 'Wait three minutes before manual replenishment'}
        $published=Assert-BootInstalledImage
        # Enrolled protected installation must already exist; never install here.
        if(-not(Test-Path -LiteralPath $bootPayload) -or -not(Test-Path -LiteralPath $bootData)){throw 'Protected r5 enrollment installation is absent'}
        $manifest=([IO.File]::ReadAllText((Join-Path $bundle 'signing-manifest.json')))|ConvertFrom-Json
        if($manifest.persistent_arming_revision -ne 5 -or $manifest.boot_policy_schema -ne 2){throw 'Replenishment requires reviewed signed r5'}
        $task=Get-ScheduledTask -TaskName $bootTaskName -ErrorAction Stop
        Assert-BootTaskIdentity $task
        $authorized=$true
        Invoke-BootLocked {
            # This explicit manual action may resume an exhausted/disabled session.
            try{$null=New-FiveBootTicket $published $null -ResumeDisabled}catch{Set-Dword AutoBootEnabled 0;Flush-ServiceKey;Set-Mode 0;throw}
        }
        Enable-ScheduledTask -TaskName $bootTaskName -ErrorAction Stop|Out-Null
    }catch{
        # Refuse precheck failures without changing an old/unverified installation.
        if($authorized){Invoke-BootLocked {Stop-BootEnrollment ('Manual replenishment failed: '+[string]$_)}}
        throw
    }
    Write-Host 'Replenished to five future full-boot attempts. No current GPU action, task start or restart.'
}
function Get-ReplenishTaskArguments {
    return '-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "'+(Join-Path $bootPayload 'UnlockAttempt-Control.ps1')+'" -Action ReplenishBudget -GpuInstanceId "'+$gpu+'" -SignerThumbprint "'+$thumb+'" -RunDirectory "'+$bootData+'"'
}
function Register-ReplenishTask {
    $name='GpuUnlock-0.10.8-ReplenishBudget'
    if(Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue){throw 'Manual replenishment task already exists; preserve it'}
    $action=New-ScheduledTaskAction -Execute (Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe') -Argument (Get-ReplenishTaskArguments)
    $principal=New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $settings=New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Minutes 5) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
    # No Trigger parameter: manual Run only, never scheduled or started here.
    Register-ScheduledTask -TaskName $name -Action $action -Principal $principal -Settings $settings|Out-Null
}
