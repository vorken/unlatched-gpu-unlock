# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Modified 2026-11-27: r4 reviewfix1 checks teardown in every status scope before accepting proof.
# Dot-sourced by the controller only for explicit boot-policy actions.
# Definitions only: importing this file performs no machine action.
$retryModule=Join-Path $PSScriptRoot 'BootRetry.ps1'
if(-not(Test-Path -LiteralPath $retryModule)){$retryModule=Join-Path $PSScriptRoot 'boot_retry.ps1'}
. $retryModule
# Modified 2026-11-28: reviewfix1 refuses release before acknowledgement/evidence save.
# Modified 2026-11-28: five durably counted attempt boots and manual replenishment.
$bootTaskName = 'GpuUnlock-0.10.8-BootHealth'
$bootInstallRoot = Join-Path ([Environment]::GetFolderPath('CommonApplicationData')) 'GpuUnlock-0.10.8'
$bootPayload = Join-Path $bootInstallRoot 'payload'
$bootData = Join-Path $bootInstallRoot 'data'

function Invoke-BootLocked([scriptblock]$Operation) {
    $mutex = [Threading.Mutex]::new($false,'Global\GpuUnlock-0.10.8-Policy')
    $held = $false
    try {
        try { $held=$mutex.WaitOne(10000) } catch [Threading.AbandonedMutexException] { $held=$true }
        if(-not $held){throw 'Another boot-policy operation is active'}
        & $Operation
    } finally { if($held){$mutex.ReleaseMutex()}; $mutex.Dispose() }
}
function Get-BootUptimeMs {
    if(-not ('GpuUnlockBootClock' -as [type])){
        Add-Type -TypeDefinition 'using System.Runtime.InteropServices; public static class GpuUnlockBootClock { [DllImport("kernel32.dll")] public static extern ulong GetTickCount64(); }'
    }
    return [GpuUnlockBootClock]::GetTickCount64()
}
function Get-BootUtc { (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime() }
function Get-BootState {
    $raw=Get-OptionalRegistryValue $serviceKey 'AutoBootState'
    if($null -eq $raw){return $null}
    $state=([string]$raw)|ConvertFrom-Json
    if($state.schema -notin @(1,2) -or $state.driver_version -ne '0.10.8.0' -or $state.pending_attempt_id -notmatch '^[0-9a-f]{16}$' -or $state.arm_hex -notmatch '^[0-9a-f]{16}$' -or $state.phase -notin @('pending','disabled') -or $state.baseline_sequence -lt 1){
        throw 'Invalid persistent boot-policy state'
    }
    if($state.armed_in_boot_utc -is [datetime]){
        if($state.armed_in_boot_utc.Kind -eq [DateTimeKind]::Unspecified){throw 'Arming boot timestamp has no zone'}
    }else{[void][datetimeoffset]::Parse($state.armed_in_boot_utc,[Globalization.CultureInfo]::InvariantCulture)}
    return Add-RetryState $state
}
function Write-BootState($State) {
    $raw=ConvertTo-Json -InputObject $State -Depth 8 -Compress
    New-ItemProperty -LiteralPath $serviceKey -Name AutoBootState -PropertyType String -Value $raw -Force | Out-Null
    Flush-ServiceKey
    if([string](Get-OptionalRegistryValue $serviceKey 'AutoBootState') -cne $raw){throw 'Boot-policy state readback failed'}
}
function Write-BootFile([string]$Path,$Value) {
    $bytes=[Text.Encoding]::UTF8.GetBytes((ConvertTo-Json -InputObject $Value -Depth 10))
    $stream=[IO.FileStream]::new($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read,4096,[IO.FileOptions]::WriteThrough)
    try{$stream.Write($bytes,0,$bytes.Length);$stream.Flush($true)}finally{$stream.Dispose()}
}
function Stop-BootEnrollment([string]$Reason,$Details=$null) {
    # Disable the native gate durably first, even if Mode or audit I/O fails.
    Set-Dword AutoBootEnabled 0; Flush-ServiceKey
    if((Get-Dword AutoBootEnabled) -ne 0){throw 'Could not disable automatic boot gate'}
    Set-Mode 0
    try {
        $state=Get-BootState
        if($null -ne $state){
            $state.phase='disabled'
            $state|Add-Member NoteProperty disabled_reason $Reason -Force
            $state|Add-Member NoteProperty disabled_utc ([datetime]::UtcNow.ToString('o')) -Force
            if($null -ne $Details){$state|Add-Member NoteProperty disabled_details $Details -Force}
            Write-BootState $state
        }
    } catch { Write-Warning "Policy disabled; state audit could not be updated: $_" }
    Write-BootMonitorStatus 'disabled' ([datetime]::MinValue) $null $null $null $Reason
    # No device stop, reset, uninstall or restart. Existing data stays intact.
    $task=Get-ScheduledTask -TaskName $bootTaskName -ErrorAction SilentlyContinue
    if($task){Disable-ScheduledTask -TaskName $bootTaskName | Out-Null}
    Write-Host "Automatic unlock disabled: $Reason. Next full boot is inert; no restart was issued."
}
function Assert-FullBootPolicy {
    $fast=Get-ItemPropertyValue -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' -Name HiberbootEnabled -ErrorAction Stop
    if($fast -isnot [int] -and $fast -isnot [uint32]){throw 'Unknown Fast Startup preference type'}
    if($fast -eq 0){return}
    if($fast -ne 1){throw 'Unknown Fast Startup preference'}
    # A saved preference cannot activate hiberboot while hibernation is disabled
    # and no hiberfile exists. Unknown/error states refuse; no setting is changed.
    $hibernate=Get-ItemPropertyValue -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Power' -Name HibernateEnabled -ErrorAction Stop
    if($hibernate -isnot [int] -and $hibernate -isnot [uint32]){throw 'Unknown hibernation setting type'}
    $hiberfile=Join-Path ([IO.Path]::GetPathRoot($env:windir)) 'hiberfil.sys'
    $present=Test-Path -LiteralPath $hiberfile -ErrorAction Stop
    if($hibernate -eq 0 -and -not $present){return}
    throw 'Fast Startup must be unavailable or explicitly disabled; this controller does not change power settings'
}
function Assert-BootInstalledImage {
    Assert-Bundle; Assert-NoConflictingPackage; Assert-Healthy; Assert-FirmwareSet $firmwareTarget
    $published=Get-RecoveryPackage
    $stack=& pnputil.exe /enum-devices /instanceid $gpu /drivers /services /stack 2>&1
    if($LASTEXITCODE -ne 0 -or ($stack|Out-String) -notmatch ('(?im)^\s*Extension Driver Names:\s*'+[regex]::Escape($published)+'\s*$')){
        throw 'Exact 0.10.8 extension is not selected'
    }
    $service=Get-CimInstance Win32_SystemDriver -Filter "Name='GpuUnlockPnp'"
    if(-not $service -or $service.State -notin @('Stopped','Running')){throw 'Driver service absent or transitioning'}
    $image=([string]$service.PathName).Trim('"') -replace '^\\SystemRoot',$env:windir
    $image=$image -replace '^\\\?\?\\',''
    if(-not(Test-Path -LiteralPath $image) -or (Get-Sha $image) -ne (Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys'))){
        throw 'Installed service image differs from this signed delivery'
    }
    return $published
}
function Test-BootRootAcl($Acl,[IO.FileAttributes]$Attributes) {
    try {
        if($Attributes -band [IO.FileAttributes]::ReparsePoint){return $false}
        if(-not $Acl.AreAccessRulesProtected -or $Acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin @('S-1-5-18','S-1-5-32-544')){return $false}
        $rules=@($Acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier]))
        if($rules.Count -ne 2){return $false}
        $seen=@()
        foreach($rule in $rules){
            if($rule.IdentityReference.Value -notin @('S-1-5-18','S-1-5-32-544') -or $rule.AccessControlType -ne 'Allow' -or
               $rule.FileSystemRights -ne [Security.AccessControl.FileSystemRights]::FullControl){return $false}
            $seen+=$rule.IdentityReference.Value
        }
        return @($seen|Select-Object -Unique).Count -eq 2
    } catch {return $false}
}
function Copy-BootProtectedFile([string]$Source,[string]$Destination,$Acl) {
    $payloadInput=[IO.File]::OpenRead($Source)
    try {
        # Exclusive creation with its final protected owner/DACL. Copy-Item
        # would initially make the caller's user SID the owner of the file.
        $payloadOutput=[IO.FileStream]::new($Destination,[IO.FileMode]::CreateNew,[Security.AccessControl.FileSystemRights]::Write,
            [IO.FileShare]::Read,4096,[IO.FileOptions]::WriteThrough,$Acl)
        try{$payloadInput.CopyTo($payloadOutput);$payloadOutput.Flush($true)}finally{$payloadOutput.Dispose()}
    } finally {$payloadInput.Dispose()}
}
function New-BootInstallation {
    if(Test-Path -LiteralPath $bootInstallRoot){throw 'Boot-policy directory already exists; retain its evidence and review before enrolling again'}
    if(Get-ScheduledTask -TaskName $bootTaskName -ErrorAction SilentlyContinue){throw 'Boot-policy task name is already in use'}
    $parent=Get-Item -LiteralPath (Split-Path -Parent $bootInstallRoot) -Force
    if($parent.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'ProgramData cannot be a reparse point'}
    $acl=[Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $inherit=[Security.AccessControl.InheritanceFlags]'ContainerInherit,ObjectInherit'
    foreach($sidText in @('S-1-5-18','S-1-5-32-544')){
        $sid=[Security.Principal.SecurityIdentifier]::new($sidText)
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($sid,'FullControl',$inherit,'None','Allow'))
    }
    $acl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
    # Windows PowerShell 5.1/.NET Framework creates the directory with its
    # protected DACL atomically; no writable-payload creation window.
    [IO.Directory]::CreateDirectory($bootInstallRoot,$acl)|Out-Null
    # CreateDirectory accepts an existing directory. Verify owner and DACL
    # after creation too, rejecting a pre-creation race or a junction.
    if(-not(Test-BootRootAcl (Get-Acl -LiteralPath $bootInstallRoot) ([IO.File]::GetAttributes($bootInstallRoot)))){throw 'Unsafe boot-policy directory owner or ACL'}
    [IO.Directory]::CreateDirectory($bootPayload,$acl)|Out-Null
    [IO.Directory]::CreateDirectory($bootData,$acl)|Out-Null
    $fileAcl=[Security.AccessControl.FileSecurity]::new()
    $fileAcl.SetAccessRuleProtection($true,$false)
    $fileAcl.SetOwner([Security.Principal.SecurityIdentifier]::new('S-1-5-32-544'))
    foreach($sidText in @('S-1-5-18','S-1-5-32-544')){
        $fileAcl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new([Security.Principal.SecurityIdentifier]::new($sidText),'FullControl','Allow'))
    }
    $manifest=([IO.File]::ReadAllText((Join-Path $bundle 'signing-manifest.json')))|ConvertFrom-Json
    foreach($entry in $manifest.files){
        $destination=[IO.Path]::GetFullPath((Join-Path $bootPayload $entry.name))
        if(-not $destination.StartsWith($bootPayload+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Invalid protected payload path'}
        [IO.Directory]::CreateDirectory((Split-Path -Parent $destination),$acl)|Out-Null
        Copy-BootProtectedFile (Join-Path $bundle $entry.name) $destination $fileAcl
        if((Get-Sha $destination) -ne $entry.sha256){throw 'Protected payload copy failed verification'}
    }
    Copy-BootProtectedFile (Join-Path $bundle 'signing-manifest.json') (Join-Path $bootPayload 'signing-manifest.json') $fileAcl
}
function Get-BootTaskArguments {
    $controller=Join-Path $bootPayload 'UnlockAttempt-Control.ps1'
    return '-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "'+$controller+'" -Action BootHealth -GpuInstanceId "'+$gpu+'" -SignerThumbprint "'+$thumb+'" -RunDirectory "'+$bootData+'"'
}
function Assert-BootTaskIdentity($Task) {
    if($Task.TaskPath -ne '\' -or $Task.Principal.UserId -notin @('SYSTEM','S-1-5-18') -or @($Task.Actions).Count -ne 1){throw 'Unexpected boot-task identity'}
    $expected=Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe'
    if($Task.Actions[0].Execute -ine $expected -or $Task.Actions[0].Arguments -cne (Get-BootTaskArguments)){throw 'Unexpected boot-task action'}
}
function Assert-ReplenishTaskIdentity($Task) {
    if($Task.TaskPath -ne '\' -or $Task.Principal.UserId -notin @('SYSTEM','S-1-5-18') -or
       @($Task.Actions).Count -ne 1 -or @($Task.Triggers|Where-Object {$null -ne $_}).Count -ne 0 -or
       $Task.Actions[0].Execute -ine (Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe') -or
       $Task.Actions[0].Arguments -cne (Get-ReplenishTaskArguments)){throw 'Unexpected manual replenishment task identity/action/trigger'}
}
function Reset-BootEnrollment {
    # Explicit operator recovery only. The gate is made inert before any task
    # or directory operation. No recursive deletion and no automatic re-enable.
    $task=Invoke-BootLocked {
        Set-Dword AutoBootEnabled 0;Flush-ServiceKey
        if((Get-Dword AutoBootEnabled) -ne 0){throw 'Could not disable automatic boot gate'}
        Set-Mode 0
        $task=Get-ScheduledTask -TaskName $bootTaskName -ErrorAction SilentlyContinue
        if($task){Assert-BootTaskIdentity $task;Disable-ScheduledTask -TaskName $bootTaskName|Out-Null}
        return $task
    }
    if($task){Stop-ScheduledTask -TaskName $bootTaskName -ErrorAction Stop}
    $manual=Get-ScheduledTask -TaskName 'GpuUnlock-0.10.8-ReplenishBudget' -ErrorAction SilentlyContinue
    if($manual){
        Assert-ReplenishTaskIdentity $manual
        Disable-ScheduledTask -TaskName 'GpuUnlock-0.10.8-ReplenishBudget'|Out-Null
        Stop-ScheduledTask -TaskName 'GpuUnlock-0.10.8-ReplenishBudget' -ErrorAction Stop
    }
    Invoke-BootLocked {
        # Either worker may have completed a replenishment while recovery was
        # stopping it. After both tasks are disabled/stopped, force the gates
        # inert again before checking state or archiving their installation.
        Set-Dword AutoBootEnabled 0;Flush-ServiceKey
        Set-Mode 0
        if((Get-Dword AutoBootEnabled) -ne 0 -or (Get-Dword Mode) -ne 0){throw 'Enrollment changed during recovery'}
        $task=Get-ScheduledTask -TaskName $bootTaskName -ErrorAction SilentlyContinue
        if($task){Assert-BootTaskIdentity $task}
        $archive=Move-BootInstallation $task
        if($task){Unregister-ScheduledTask -TaskName $bootTaskName -Confirm:$false}
        if($manual){Assert-ReplenishTaskIdentity $manual;Unregister-ScheduledTask -TaskName 'GpuUnlock-0.10.8-ReplenishBudget' -Confirm:$false}
        Write-Host "Automatic arming reset; evidence archive: $archive. EnableBoot requires a new explicit action."
    }
}
function Move-BootInstallation($Task) {
    if(-not(Test-Path -LiteralPath $bootInstallRoot)){
        if($Task){throw 'Matching task exists without retained evidence; preserve its definition before manual recovery'}
        return 'no retained installation'
    }
    $parent=[IO.Path]::GetFullPath((Split-Path -Parent $bootInstallRoot))
    $root=[IO.Path]::GetFullPath($bootInstallRoot)
    if($root -ine (Join-Path $parent 'GpuUnlock-0.10.8') -or
       ([IO.File]::GetAttributes($parent) -band [IO.FileAttributes]::ReparsePoint)){throw 'Unexpected recovery path'}
    if(-not(Test-BootRootAcl (Get-Acl -LiteralPath $root) ([IO.File]::GetAttributes($root)))){throw 'Unsafe retained installation ACL or reparse point'}
    $pending=[Collections.Generic.Stack[string]]::new();$pending.Push($root)
    while($pending.Count){
        foreach($entry in Get-ChildItem -LiteralPath $pending.Pop() -Force){
            # Inspect each child before descending; never traverse a junction.
            if($entry.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Retained evidence contains a reparse point'}
            if(-not(Test-BootEvidenceAcl (Get-Acl -LiteralPath $entry.FullName))){throw 'Unsafe retained evidence ACL'}
            if($entry.PSIsContainer){$pending.Push($entry.FullName)}
        }
    }
    if($Task){
        $xml=Export-ScheduledTask -TaskName $bootTaskName
        Write-BootFile (Join-Path $bootData ('task-'+[guid]::NewGuid().ToString('N')+'.json')) @{xml=$xml}
    }
    $archive=[IO.Path]::GetFullPath((Join-Path $parent ('GpuUnlock-0.10.8-archive-'+[guid]::NewGuid().ToString('N'))))
    # Both resolved paths must be siblings beneath the verified parent. Move
    # fails if the destination already exists and preserves the protected ACL.
    if((Split-Path -Parent $root) -ine $parent -or (Split-Path -Parent $archive) -ine $parent -or
       -not (Split-Path -Leaf $archive).StartsWith('GpuUnlock-0.10.8-archive-')){throw 'Archive path escapes recovery scope'}
    [IO.Directory]::Move($root,$archive)
    return $archive
}
function Test-BootEvidenceAcl($Acl) {
    try {
        if($Acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin @('S-1-5-18','S-1-5-32-544')){return $false}
        $rules=@($Acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier]))
        if($rules.Count -ne 2){return $false}
        $seen=@{}
        foreach($rule in $rules){
            $sid=$rule.IdentityReference.Value
            if($sid -notin @('S-1-5-18','S-1-5-32-544') -or $seen.ContainsKey($sid) -or
               $rule.AccessControlType -ne 'Allow' -or $rule.FileSystemRights -ne 'FullControl'){return $false}
            $seen[$sid]=$true
        }
        return $seen.Count -eq 2
    } catch {return $false}
}
function Register-BootMonitor {
    $exe=Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $controller=Join-Path $bootPayload 'UnlockAttempt-Control.ps1'
    $arguments=Get-BootTaskArguments
    $action=New-ScheduledTaskAction -Execute $exe -Argument $arguments
    $trigger=New-ScheduledTaskTrigger -AtStartup
    $principal=New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $settings=New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -ExecutionTimeLimit ([timespan]::Zero) -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
    Register-ScheduledTask -TaskName $bootTaskName -Action $action -Trigger $trigger -Principal $principal -Settings $settings | Out-Null
}
function Get-BootWord([byte[]]$Bytes,[int]$Index){[BitConverter]::ToUInt32($Bytes,$Index*4)}
function Get-BootId([byte[]]$Bytes,[int]$Lo,[int]$Hi){'{0:x8}{1:x8}' -f (Get-BootWord $Bytes $Hi),(Get-BootWord $Bytes $Lo)}
function Test-BootProof([byte[]]$Startup,[byte[]]$Unlock,[byte[]]$Handoff,$State,[datetime]$BootUtc) {
    $sequence=0
    if($null -ne $Startup -and $Startup.Length -eq 2176){$sequence=Get-BootWord $Startup 3}
    try {
        if($null -eq $Startup -or $null -eq $Unlock -or $null -eq $Handoff){throw 'Missing startup/unlock/handoff record'}
        if($Startup.Length -ne 2176 -or $Unlock.Length -ne 5068 -or $Handoff.Length -ne 12416){throw 'Record size'}
        if((Get-BootWord $Startup 0) -ne 1347703623 -or (Get-BootWord $Startup 1) -ne 1 -or (Get-BootWord $Startup 2) -ne 2176 -or
           (Get-BootWord $Unlock 0) -ne 1263293767 -or (Get-BootWord $Unlock 1) -ne 2 -or (Get-BootWord $Unlock 2) -ne 5068 -or
           (Get-BootWord $Handoff 0) -ne 1179144263 -or (Get-BootWord $Handoff 1) -ne 1 -or (Get-BootWord $Handoff 2) -ne 12416){throw 'Record ABI'}
        $bootFile=([uint64](Get-BootWord $Startup 16) -shl 32) -bor [uint64](Get-BootWord $Startup 15)
        $loadFile=([uint64](Get-BootWord $Startup 14) -shl 32) -bor [uint64](Get-BootWord $Startup 13)
        $nativeBoot=[datetime]::FromFileTimeUtc([long]$bootFile)
        $load=[datetime]::FromFileTimeUtc([long]$loadFile)
        if([math]::Abs(($nativeBoot-$BootUtc).TotalSeconds) -gt 5 -or $load -lt $BootUtc.AddSeconds(-5) -or $load -gt [datetime]::UtcNow.AddSeconds(5)){throw 'Record boot'}
        if((Get-BootWord $Startup 3) -le $State.baseline_sequence -or (Get-BootWord $Startup 6) -ne 0 -or
           (Get-BootWord $Startup 17) -ne 0 -or (Get-BootWord $Startup 19) -ne 0 -or
           ((Get-BootWord $Startup 20) -ne 4 -and -not ((Get-BootWord $Unlock 9) -eq 4 -and (Get-BootWord $Startup 20) -eq 0)) -or (Get-BootWord $Startup 21) -ne 4){throw 'Startup admission'}
        $count=Get-BootWord $Startup 5
        if($count -gt 64){throw 'Startup event count'}
        $shutdownEvents=0
        for($i=0;$i -lt $count;$i++){
            $word=24+8*$i
            if((Get-BootWord $Startup $word) -eq 27){throw 'Hardware released before startup acknowledgement'}
            if((Get-BootWord $Startup $word) -eq 58){
                $shutdownEvents++
                $stamp=([uint64](Get-BootWord $Startup ($word+3)) -shl 32) -bor [uint64](Get-BootWord $Startup ($word+2))
                $arm=([uint64](Get-BootWord $Unlock 7) -shl 32) -bor [uint64](Get-BootWord $Unlock 6)
                if((Get-BootWord $Startup ($word+1)) -ne 0 -or $stamp -le $arm -or $stamp -gt $bootFile -or
                   (Get-BootWord $Startup ($word+4)) -ne (Get-BootWord $Unlock 6) -or
                   (Get-BootWord $Startup ($word+5)) -ne (Get-BootWord $Unlock 7)){throw 'Shutdown admission'}
            }
        }
        if((Get-BootWord $Unlock 9) -eq 2 -and $shutdownEvents -ne 1){throw 'Missing unique shutdown admission'}
        if((Get-BootWord $Unlock 9) -eq 4){
            if($State.schema -ne 2 -or $State.retry_max -ne 5 -or $State.retry_used -lt 1 -or $State.retry_used -gt 5 -or
               $State.retry_last_boot_filetime -ne $bootFile){throw 'Retry journal boot pairing'}
            $admit=0;$spent=0
            for($i=0;$i -lt $count;$i++){
                $word=24+8*$i;$code=Get-BootWord $Startup $word
                if($code -eq 59 -and (Get-BootWord $Startup ($word+1)) -eq 0){
                    $admit++
                    if((Get-BootWord $Startup ($word+2)) -ne ($State.retry_used-1) -or (Get-BootWord $Startup ($word+3)) -ne 5){throw 'Retry admission count'}
                }
                if($code -eq 60 -and (Get-BootWord $Startup ($word+1)) -eq 0){
                    $spent++
                    if((Get-BootWord $Startup ($word+2)) -ne $State.retry_used -or
                       (Get-BootWord $Startup ($word+3)) -ne (5-$State.retry_used) -or
                       (Get-BootId $Startup ($word+4) ($word+5)) -cne $State.pending_attempt_id){throw 'Retry spending count/identity'}
                }
            }
            if($admit -ne 1 -or $spent -ne 1){throw 'Missing unique retry admission/spending'}
        }
        if((Get-BootId $Unlock 6 7) -cne $State.arm_hex -or (Get-BootId $Unlock 4 5) -cne $State.pending_attempt_id -or (Get-BootId $Handoff 3 4) -cne $State.pending_attempt_id){throw 'Attempt pairing'}
        foreach($index in @(10,11,12,16,17,19,20,22,33,35,36)){if((Get-BootWord $Unlock $index) -ne 0){throw 'Attempt failure'}}
        if((Get-BootWord $Unlock 3) -ne 5 -or (Get-BootWord $Unlock 9) -notin @(2,4) -or (Get-BootWord $Unlock 15) -ne 1 -or
           (Get-BootWord $Unlock 21) -ne 4096 -or (Get-BootWord $Unlock 27) -ne 2290649224 -or
           ((Get-BootWord $Unlock 28) -band 15) -ne 8 -or (Get-BootWord $Unlock 31) -ne 1){throw 'Engine completion'}
        if((Get-BootWord $Handoff 5) -ne 4096 -or (Get-BootWord $Handoff 6) -ne 7 -or
           (Get-BootWord $Handoff 7) -ne 0 -or (Get-BootWord $Handoff 8) -ne 0 -or
           (Get-BootWord $Handoff 9) -notin @(2,3) -or (Get-BootWord $Handoff 18) -ne 0 -or
           (Get-BootWord $Handoff 19) -ne 0 -or (Get-BootWord $Handoff 20) -ne 0){throw 'MSI completion'}
        $offset=[int](Get-BootWord $Handoff 12);$length=[int](Get-BootWord $Handoff 13)
        if($offset -lt 64 -or $offset%4 -ne 0 -or $length -notin @(12,16,20,24) -or $offset+$length -gt 256){throw 'MSI bounds'}
        for($i=0;$i -lt $length;$i++){if($Handoff[128+$offset+$i] -ne $Handoff[8320+$offset+$i]){throw 'MSI readback'}}
        if(($Handoff[8320+$offset+2] -band 1) -ne 1){throw 'MSI disabled at handoff'}
        return [pscustomobject]@{valid=$true;reason='paired engine and MSI handoff';sequence=(Get-BootWord $Startup 3)}
    } catch {return [pscustomobject]@{valid=$false;reason=$_.Exception.Message;sequence=$sequence;terminal=($_.Exception.Message -eq 'Hardware released before startup acknowledgement')}}
}
function New-BootWatchAnchor([byte[]]$Startup,[byte[]]$Unlock,[byte[]]$Handoff,$State,[datetime]$BootUtc) {
    $proof=Test-BootProof $Startup $Unlock $Handoff $State $BootUtc
    if(-not $proof.valid){throw ('Cannot anchor incomplete startup proof: '+$proof.reason)}
    $count=Get-BootWord $Startup 5
    if($count -lt 1 -or $count -gt 64 -or (Get-BootWord $Startup 4) -ne $count){throw 'Cannot anchor inconsistent startup counters'}
    return [pscustomobject]@{startup=[byte[]]$Startup.Clone();unlock=[byte[]]$Unlock.Clone();
        handoff=[byte[]]$Handoff.Clone();sequence=$proof.sequence;count=$count}
}
function Read-BootWatchAnchor([string]$Evidence,$State,[datetime]$BootUtc) {
    $startup=[IO.File]::ReadAllBytes((Join-Path $Evidence 'StartupLatest.bin'))
    $unlock=[IO.File]::ReadAllBytes((Join-Path $Evidence 'UnlockRecord.bin'))
    $handoff=[IO.File]::ReadAllBytes((Join-Path $Evidence 'PciHandoffRecord.bin'))
    return New-BootWatchAnchor $startup $unlock $handoff $State $BootUtc
}
function Test-BootIdleEvent([byte[]]$Startup,[int]$Word) {
    $code=Get-BootWord $Startup $Word
    return ($code -in @(24,25) -and (Get-BootWord $Startup ($Word+1)) -eq 0 -and
        (Get-BootWord $Startup ($Word+2)) -eq 4 -and
        (Get-BootWord $Startup ($Word+3)) -eq [uint32]($code -eq 24) -and
        (Get-BootWord $Startup ($Word+4)) -eq 0 -and (Get-BootWord $Startup ($Word+5)) -eq 0)
}
function Test-BootWatchProof([byte[]]$Startup,[byte[]]$Unlock,[byte[]]$Handoff,[byte[]]$Teardown,$Anchor,$State,[datetime]$BootUtc) {
    $sequence=0;$total=0;$count=0;$dropped=0
    try {
        if($Startup.Length -ne 2176 -or $Unlock.Length -ne 5068 -or $Handoff.Length -ne 12416){throw 'Watch record size'}
        $sequence=Get-BootWord $Startup 3;$total=Get-BootWord $Startup 4
        $count=Get-BootWord $Startup 5;$dropped=Get-BootWord $Startup 6
        $accepted=Test-BootProof $Anchor.startup $Anchor.unlock $Anchor.handoff $State $BootUtc
        if(-not $accepted.valid -or $Anchor.sequence -ne $accepted.sequence -or
           $Anchor.count -ne (Get-BootWord $Anchor.startup 5)){throw 'Accepted startup anchor changed'}
        # Preserve the accepted admission fields and prefix. Only diagnostic
        # counters and the Latest slot may subsequently grow.
        for($word=0;$word -lt 24;$word++){
            if($word -notin @(4,5,6) -and (Get-BootWord $Startup $word) -ne (Get-BootWord $Anchor.startup $word)){throw ('Watch startup header changed at word '+$word)}
        }
        if($count -gt 64 -or $count -lt $Anchor.count -or $total -lt (Get-BootWord $Anchor.startup 4) -or
           $count -ne [math]::Min([uint64]$total,64) -or [uint64]$dropped -lt ([uint64]$total-[uint64]$count)){throw 'Watch startup counters inconsistent'}
        for($i=96;$i -lt 96+32*$Anchor.count;$i++){
            if($Startup[$i] -ne $Anchor.startup[$i]){throw 'Accepted startup event changed'}
        }
        # Retained later events may be successful idle D0<->D3 callbacks.
        # Release/reprepare/cancel events do not qualify as idle telemetry.
        for($i=$Anchor.count;$i -lt $count;$i++){
            if(-not(Test-BootIdleEvent $Startup (24+8*$i))){throw 'Unexpected post-ack power/lifecycle event'}
        }
        if($total -gt (Get-BootWord $Anchor.startup 4)){
            if(-not(Test-BootIdleEvent $Startup 536)){throw 'Unexpected latest post-ack power/lifecycle event'}
        } else {
            for($i=2144;$i -lt 2176;$i++){if($Startup[$i] -ne $Anchor.startup[$i]){throw 'Latest event changed without append'}}
        }
        if([Convert]::ToBase64String($Unlock) -cne [Convert]::ToBase64String($Anchor.unlock)){throw 'Accepted unlock record changed'}
        if([Convert]::ToBase64String($Handoff) -cne [Convert]::ToBase64String($Anchor.handoff)){throw 'Accepted MSI handoff record changed'}
        # Release has a separate receipt even when the bounded trace is full.
        # Historical receipts from other attempts do not cancel this attempt.
        if($null -ne $Teardown -and $Teardown.Length){
            if($Teardown.Length -ne 4224 -or (Get-BootWord $Teardown 0) -ne 1146376263 -or
               (Get-BootWord $Teardown 1) -ne 1 -or (Get-BootWord $Teardown 2) -ne 4224){throw 'Watch teardown ABI'}
            if((Get-BootId $Teardown 3 4) -ceq $State.pending_attempt_id){throw 'Acknowledged attempt released hardware'}
        }
        return [pscustomobject]@{valid=$true;reason='accepted proof unchanged; later idle telemetry is diagnostic';
            sequence=$sequence;total=$total;count=$count;dropped=$dropped}
    } catch {
        return [pscustomobject]@{valid=$false;reason=$_.Exception.Message;sequence=$sequence;total=$total;count=$count;dropped=$dropped}
    }
}
function Read-BootWatchProof($State,[datetime]$BootUtc,$Anchor) {
    [byte[]]$startup=Get-OptionalRegistryValue $serviceKey StartupLatest
    $proof=[pscustomobject]@{valid=$false;reason='No matching watched status scope';sequence=0;total=0;count=0;dropped=0}
    # A valid alias must not hide a release receipt in the other legacy scope.
    $teardowns=@{}
    foreach($key in $statusKeys){
        [byte[]]$receipt=Get-OptionalRegistryValue $key PciTeardownRecord
        $teardowns[$key]=$receipt
        if($null -ne $receipt -and $receipt.Length -ge 20 -and
           (Get-BootId $receipt 3 4) -ceq $State.pending_attempt_id){
            $sequence=0;$total=0;$count=0;$dropped=0
            if($null -ne $startup -and $startup.Length -eq 2176){
                $sequence=Get-BootWord $startup 3;$total=Get-BootWord $startup 4
                $count=Get-BootWord $startup 5;$dropped=Get-BootWord $startup 6
            }
            return [pscustomobject]@{valid=$false;reason='Acknowledged attempt released hardware in a status scope';
                sequence=$sequence;total=$total;count=$count;dropped=$dropped}
        }
    }
    foreach($key in $statusKeys){
        [byte[]]$unlock=Get-OptionalRegistryValue $key UnlockRecord
        [byte[]]$handoff=Get-OptionalRegistryValue $key PciHandoffRecord
        [byte[]]$teardown=$teardowns[$key]
        $proof=Test-BootWatchProof $startup $unlock $handoff $teardown $Anchor $State $BootUtc
        if($proof.valid){return $proof}
    }
    return $proof
}
function Assert-BootWatchImage([string]$ExpectedSha) {
    if($ExpectedSha -notmatch '^[0-9a-f]{64}$'){throw 'Watch image digest missing'}
    $path=[string](Get-OptionalRegistryValue (Split-Path -Parent $serviceKey) ImagePath)
    if(-not $path){throw 'Watch service image binding missing'}
    $path=$path.Trim('"') -replace '^\\SystemRoot',$env:windir
    $path=$path -replace '^\\\?\?\\',''
    if((Get-Sha $path) -cne $ExpectedSha -or
       (Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys')) -cne $ExpectedSha){throw 'Watch installed or payload image changed'}
}
function New-BootFailureDetails([string]$Phase,$Proof,$Health) {
    $details=[ordered]@{sampled_utc=[datetime]::UtcNow.ToString('o');phase=$Phase}
    foreach($item in @(@('proof_valid',$Proof,'valid'),@('proof_reason',$Proof,'reason'),
        @('startup_sequence',$Proof,'sequence'),@('startup_total',$Proof,'total'),
        @('startup_count',$Proof,'count'),@('startup_dropped',$Proof,'dropped'),
        @('nvidia_healthy',$Health,'healthy'),@('nvidia_problem',$Health,'problem'),
        @('nvidia_status',$Health,'status'),@('nvidia_node_status',$Health,'node_status'),
        @('nvidia_service',$Health,'service'),@('nvidia_query_error',$Health,'query_error'))){
        $value=$null
        if($null -ne $item[1]){
            $property=$item[1].PSObject.Properties[$item[2]]
            if($null -ne $property){$value=$property.Value}
        }
        $details[$item[0]]=$value
    }
    return [pscustomobject]$details
}
function Write-BootMonitorStatus([string]$Phase,[datetime]$BootUtc,$State,$Proof,$Health,[string]$Reason='') {
    # Diagnostic only: never authorizes an attempt and never flushes a hive.
    # A failed status publication must not change enrollment.
    try {
        $attempt=$null
        if($null -ne $State -and $null -ne $State.PSObject.Properties['pending_attempt_id']){$attempt=[string]$State.pending_attempt_id}
        $bootText=$null;if($BootUtc -ne [datetime]::MinValue){$bootText=$BootUtc.ToUniversalTime().ToString('o')}
        $retryBudget=$null
        try {
            $retry=Read-RetryJournal (Get-OptionalRegistryValue $serviceKey BootRetryJournal)
            $retryBudget=[ordered]@{max=$retry.max;used=$retry.used;remaining=$retry.remaining;session_id=$retry.session_id}
        }catch{}
        $value=[ordered]@{retry_budget=$retryBudget;schema=1;monitor_revision=5;sampled_utc=[datetime]::UtcNow.ToString('o');
            phase=$Phase;boot_utc=$bootText;acknowledged_attempt=$attempt;reason=$Reason;
            details=(New-BootFailureDetails $Phase $Proof $Health);runtime_rate_measured=$false}
        $raw=ConvertTo-Json -InputObject $value -Depth 6 -Compress
        New-ItemProperty -LiteralPath $serviceKey -Name BootMonitorStatus -PropertyType String -Value $raw -Force | Out-Null
    } catch {Write-Warning ('Monitor status could not be published: '+$_.Exception.Message)}
}

function Test-PreAckRelease($State,[byte[]]$Startup) {
    # In policy 4 the JSON pending ID denotes the previous attempt until the
    # next Fill spends the journal. Do not confuse its historical teardown
    # with a release in this boot while waiting for a delayed Fill.
    if($null -ne $State.PSObject.Properties['schema'] -and $State.schema -eq 2){
        if($null -eq $Startup -or $Startup.Length -ne 2176){return $false}
        $bootFile=([uint64](Get-BootWord $Startup 16) -shl 32) -bor [uint64](Get-BootWord $Startup 15)
        if($State.retry_last_boot_filetime -ne $bootFile){return $false}
    }
    foreach($scopeKey in $statusKeys){
        [byte[]]$preAckReceipt=Get-OptionalRegistryValue $scopeKey PciTeardownRecord
        if($null -ne $preAckReceipt -and $preAckReceipt.Length -ge 20 -and
           (Get-BootId $preAckReceipt 3 4) -ceq $State.pending_attempt_id){return $true}
    }
    return $false
}
function Read-BootProof($State,[datetime]$BootUtc) {
    $first=$null
    [byte[]]$startup=Get-OptionalRegistryValue $serviceKey StartupLatest
    if(Test-PreAckRelease $State $startup){
        return [pscustomobject]@{valid=$false;reason='Current attempt released hardware before acknowledgement';
            sequence=$(if($null -ne $startup -and $startup.Length -eq 2176){Get-BootWord $startup 3}else{0});terminal=$true}
    }
    foreach($key in $statusKeys){
        [byte[]]$unlock=Get-OptionalRegistryValue $key UnlockRecord
        [byte[]]$handoff=Get-OptionalRegistryValue $key PciHandoffRecord
        if($null -eq $unlock -and $null -eq $handoff){continue}
        $proof=Test-BootProof $startup $unlock $handoff $State $BootUtc
        if($proof.valid){return $proof}
        if($null -ne $unlock -and $unlock.Length -eq 5068 -and
           (Get-BootWord $unlock 0) -eq 1263293767 -and (Get-BootWord $unlock 9) -eq 4 -and
           (Get-BootId $unlock 4 5) -ceq $State.pending_attempt_id){
            if((Get-BootWord $unlock 10) -ne 0 -or (Get-BootWord $unlock 22) -ne 0 -or
               (Get-BootWord $unlock 33) -ne 0 -or (Get-BootWord $unlock 35) -ne 0 -or (Get-BootWord $unlock 36) -ne 0){
                $proof|Add-Member NoteProperty terminal $true -Force
                return $proof
            }
        }
        if($null -ne $handoff -and $handoff.Length -eq 12416 -and
           (Get-BootWord $handoff 0) -eq 1179144263 -and
           (Get-BootId $handoff 3 4) -ceq $State.pending_attempt_id -and
           (Get-BootWord $handoff 9) -eq 4){
            $proof|Add-Member NoteProperty terminal $true -Force
            return $proof
        }
        if($null -eq $first){$first=$proof}
    }
    if($null -ne $first){return $first}
    return Test-BootProof $startup $null $null $State $BootUtc
}
function Save-BootPolicyEvidence($State,[datetime]$BootUtc) {
    $precheck=Read-BootProof $State $BootUtc
    if(-not $precheck.valid){throw ('Startup proof no longer current before evidence save: '+$precheck.reason)}
    [byte[]]$startup=Get-OptionalRegistryValue $serviceKey StartupLatest
    foreach($key in $statusKeys){
        [byte[]]$unlock=Get-OptionalRegistryValue $key UnlockRecord
        [byte[]]$handoff=Get-OptionalRegistryValue $key PciHandoffRecord
        $proof=Test-BootProof $startup $unlock $handoff $State $BootUtc
        if(-not $proof.valid){continue}
        $folder=Join-Path $bootData ('proof-'+$State.pending_attempt_id+'-'+[guid]::NewGuid().ToString('N'))
        [IO.Directory]::CreateDirectory($folder)|Out-Null
        foreach($item in @(@('StartupLatest.bin',$startup),@('UnlockRecord.bin',$unlock),@('PciHandoffRecord.bin',$handoff))){
            $stream=[IO.FileStream]::new((Join-Path $folder $item[0]),[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read,4096,[IO.FileOptions]::WriteThrough)
            try{$stream.Write($item[1],0,$item[1].Length);$stream.Flush($true)}finally{$stream.Dispose()}
        }
        Write-BootFile (Join-Path $folder 'identity.json') @{attempt_id=$State.pending_attempt_id;boot_utc=$BootUtc.ToString('o');sequence=$proof.sequence}
        $postcheck=Read-BootProof $State $BootUtc
        if(-not $postcheck.valid){throw ('Startup proof changed while evidence was saved: '+$postcheck.reason)}
        return $folder
    }
    throw 'Paired proof changed before evidence preservation; no renewal'
}
function Get-BootNvidiaHealth {
    try {
        $device=Get-PnpDevice -InstanceId $gpu -ErrorAction Stop
        $problem=[uint32](Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_ProblemCode -ErrorAction Stop).Data
        $node=[uint32](Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_DevNodeStatus -ErrorAction Stop).Data
        $service=[string](Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_Service -ErrorAction Stop).Data
        return [pscustomobject]@{healthy=($device.Status -eq 'OK' -and $problem -eq 0 -and ($node -band 8) -ne 0 -and $service -eq 'nvlddmkm');
            problem=$problem;status=[string]$device.Status;node_status=$node;service=$service;query_error=$null}
    } catch {return [pscustomobject]@{healthy=$false;problem=0;status=$null;node_status=$null;service=$null;query_error=$_.Exception.Message}}
}
function Get-BootDecision([bool]$ProofValid,[bool]$Healthy,[uint32]$Problem,[double]$Elapsed,[double]$Stable,[uint64]$UptimeMs) {
    if($Problem -ne 0){return 'disable'}
    if($Elapsed -ge 300){return 'disable'}
    if($ProofValid -and $Healthy -and $Stable -ge 60 -and $UptimeMs -ge 180000){return 'renew'}
    return 'wait'
}
function New-BootTicket([string]$Published,$Previous) { return New-FiveBootTicket $Published $Previous }
function Enable-BootPolicy {
    Assert-FullBootPolicy
    if((Get-BootUptimeMs) -lt 180000){throw 'Wait until three minutes after kernel startup before enabling boot enrollment'}
    $published=Assert-BootInstalledImage
    if((Get-Dword Mode) -ne 0){throw 'Disarm before enabling boot enrollment'}
    if($null -ne (Get-OptionalRegistryValue $serviceKey AutoBootEnabled) -and (Get-Dword AutoBootEnabled) -ne 0){throw 'Automatic enrollment already exists'}
    if(-not(Test-Path -LiteralPath (Join-Path $RunDirectory 'inert-install.json'))){throw 'Complete the inert installation first'}
    try {
        New-BootInstallation
        Copy-Item -LiteralPath $publishedFile -Destination (Join-Path $bootData 'published-inf.txt')
        Register-BootMonitor
        Register-ReplenishTask
        Invoke-BootLocked {Set-Dword AutoBootEnabled 1;Flush-ServiceKey;New-BootTicket $published $null | Out-Null}
    } catch {Invoke-BootLocked {Stop-BootEnrollment 'enrollment failed'};throw}
    Write-Host 'Enrolled for up to five full-boot attempts. A matching successful boot and 60 healthy seconds replenish five attempts. No restart issued.'
}
function Invoke-BootHealth {
    $failureDetails=$null
    # Executable payload must be the protected installed copy, never an E:
    # working tree, download, user-writable run folder or arbitrary task argument.
    try {
        if([IO.Path]::GetFullPath($bundle) -ine [IO.Path]::GetFullPath($bootPayload) -or
           [IO.Path]::GetFullPath($RunDirectory) -ine [IO.Path]::GetFullPath($bootData)){throw 'Boot monitor is outside its protected installation'}
        if((Get-Dword AutoBootEnabled) -ne 1){return}
        Assert-FullBootPolicy;Assert-Bundle
        $boot=Get-BootUtc;$state=Get-BootState
        if($null -eq $state -or $state.phase -ne 'pending'){throw 'No pending enrolled ticket'}
        if(([datetimeoffset]$state.armed_in_boot_utc).UtcDateTime -eq $boot){return} # Already primed for a later boot.
        if($state.schema -ne 2 -and (Get-Dword Mode) -ne 0){throw 'This boot did not consume its Fill ticket'}
        $began=Get-BootUptimeMs;$stableAt=$null;$proof=$null
        while((Get-Dword AutoBootEnabled) -eq 1){
            if($state.schema -eq 2){
                $freshState=Get-BootState
                # A delayed first Fill may spend the journal after task start.
                # An explicit manual reset creates a different future session;
                # this worker must not cancel or acknowledge that replacement.
                if($freshState.retry_session_id -cne $state.retry_session_id){return}
                $state=$freshState
            }
            $uptime=Get-BootUptimeMs
            if($uptime -lt $began){throw 'Monotonic boot clock moved backwards'}
            $elapsed=($uptime-$began)/1000.0
            $proof=Read-BootProof $state $boot;$health=Get-BootNvidiaHealth
            $failureDetails=New-BootFailureDetails 'startup' $proof $health
            if($null -ne $proof.PSObject.Properties['terminal'] -and $proof.terminal){throw ('Current attempt explicitly failed: '+$proof.reason)}
            if($proof.valid -and $health.healthy){if($null -eq $stableAt){$stableAt=$elapsed}}else{$stableAt=$null}
            $stable=if($null -eq $stableAt){0}else{$elapsed-$stableAt}
            $decision=Get-BootDecision $proof.valid $health.healthy $health.problem $elapsed $stable $uptime
            if($decision -eq 'disable' -and $state.schema -eq 2 -and $elapsed -ge 300 -and $health.healthy){
                $current=Get-BootState
                if($current.retry_used -ge 1 -and $current.retry_remaining -gt 0){
                    Write-BootMonitorStatus 'retry_pending' $boot $current $proof $health 'Unconfirmed boot; bounded retry retained'
                    Write-BootFile (Join-Path $bootData ('retry-pending-'+$current.pending_attempt_id+'-'+[guid]::NewGuid().ToString('N')+'.json')) (New-BootFailureDetails 'retry_pending' $proof $health)
                    return
                }
            }
            if($decision -eq 'disable'){throw "Startup not confirmed: $($proof.reason); NVIDIA problem $($health.problem)"}
            if($decision -eq 'renew'){break}
            Start-Sleep -Seconds 2
        }
        if((Get-Dword AutoBootEnabled) -ne 1){return}
        $published=Assert-BootInstalledImage
        $evidence=Save-BootPolicyEvidence $state $boot
        $anchor=Read-BootWatchAnchor $evidence $state $boot
        $watchImageSha=Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys')
        $ack=[ordered]@{attempt_id=$state.pending_attempt_id;boot_utc=$boot.ToString('o');acknowledged_utc=[datetime]::UtcNow.ToString('o');startup_sequence=$anchor.sequence;evidence=$evidence}
        Write-BootFile (Join-Path $bootData ("ack-$($state.pending_attempt_id).json")) $ack
        Invoke-BootLocked {
            $live=Get-BootState
            if((Get-Dword AutoBootEnabled) -ne 1 -or $live.pending_attempt_id -cne $state.pending_attempt_id -or (Get-Dword Mode) -ne 0){throw 'Enrollment changed during startup review'}
            New-BootTicket $published $ack | Out-Null
        }
        Write-BootMonitorStatus 'watching' $boot $state $proof $health
        # Keep the complete accepted proof in memory. Subsequent idle telemetry
        # is diagnostic; boot/load/attempt identity and paired records stay fixed.
        # A crash-left ticket is still refused by native clean-shutdown admission.
        while((Get-Dword AutoBootEnabled) -eq 1){
            Start-Sleep -Seconds 30
            if((Get-Dword AutoBootEnabled) -ne 1){return}
            $health=Get-BootNvidiaHealth;$proof=Read-BootWatchProof $state $boot $anchor
            $failureDetails=New-BootFailureDetails 'watch' $proof $health
            Assert-FullBootPolicy
            if(-not $health.healthy -or -not $proof.valid){throw 'NVIDIA health or same-boot evidence was lost after acknowledgement'}
            Assert-BootWatchImage $watchImageSha
            Write-BootMonitorStatus 'watching' $boot $state $proof $health
        }
    } catch {Invoke-BootLocked {Stop-BootEnrollment ([string]$_) $failureDetails};throw}
}
