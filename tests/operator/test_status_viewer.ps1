# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only viewer/task-preview models. Neither entry point is executed.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$asts=@()
foreach($name in @('show_unlock_status.ps1','prepare_status_task.ps1')){
    $t=$null;$e=$null;$ast=[Management.Automation.Language.Parser]::ParseFile((Join-Path $root ('windows\'+$name)),[ref]$t,[ref]$e)
    if(@($e).Count){throw ($e -join '; ')};$asts+=@($ast)
    foreach($fn in $ast.FindAll({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst]},$true)){
        . ([scriptblock]::Create($fn.Extent.Text))
    }
}
$script:checks=0
function Check([bool]$Ok,[string]$Name){if(-not $Ok){throw ('FAIL: '+$Name)};$script:checks++;Write-Output ('PASS: '+$Name)}
function Denied([scriptblock]$Body,[string]$Name){$denied=$false;try{&$Body|Out-Null}catch{$denied=$true};Check $denied $Name}
$boot=([datetime]'2026-11-27T20:24:34Z').ToUniversalTime();$now=$boot.AddMinutes(10)
function Values {
    $state=[ordered]@{schema=1;driver_version='0.10.8.0';phase='pending';pending_attempt_id='1111222233334444';
        armed_in_boot_utc=$boot.ToString('o');last_acknowledged=@{attempt_id='aaaabbbbccccdddd';boot_utc=$boot.ToString('o');startup_sequence=18}}
    $status=[ordered]@{schema=1;monitor_revision=4;sampled_utc=$now.AddSeconds(-30).ToString('o');phase='watching';
        boot_utc=$boot.ToString('o');acknowledged_attempt='aaaabbbbccccdddd';runtime_rate_measured=$false;
        details=@{proof_valid=$true;nvidia_healthy=$true;nvidia_problem=0;startup_sequence=18;startup_dropped=216}}
    return @{Mode=4;AutoBootEnabled=1;AutoBootState=(ConvertTo-Json -InputObject $state -Depth 6 -Compress);
        BootMonitorStatus=(ConvertTo-Json -InputObject $status -Depth 6 -Compress)}
}
$values=Values;$r=Get-UnlockStatusModel $values $boot $now
Check ($r.level -eq 'confirmed' -and $r.boot_unlock_acknowledged -and $r.monitor_healthy -and $r.next_full_boot_ticket_present) 'fresh paired heartbeat confirms boot and future enrollment'
Check (-not $r.runtime_tensor_rate_verified) 'viewer never equates boot proof with current measured throughput'
foreach($change in @('stale','future-clock','other-boot','other-attempt','other-sequence','unhealthy','code43','proof-lost','old-revision')){
    $v=Values;$h=$v.BootMonitorStatus|ConvertFrom-Json
    switch($change){
        'stale' {$h.sampled_utc=$now.AddSeconds(-91).ToString('o')}
        'future-clock' {$h.sampled_utc=$now.AddSeconds(6).ToString('o')}
        'other-boot' {$h.boot_utc=$boot.AddMinutes(-10).ToString('o')}
        'other-attempt' {$h.acknowledged_attempt='eeeeffff00001111'}
        'other-sequence' {$h.details.startup_sequence=19}
        'unhealthy' {$h.details.nvidia_healthy=$false}
        'code43' {$h.details.nvidia_problem=43}
        'proof-lost' {$h.details.proof_valid=$false}
        'old-revision' {$h.monitor_revision=3}
    }
    $v.BootMonitorStatus=ConvertTo-Json -InputObject $h -Depth 6 -Compress
    $r=Get-UnlockStatusModel $v $boot $now
    Check ($r.level -ne 'confirmed' -and -not $r.monitor_healthy) ('viewer refuses healthy confirmation for '+$change)
}
$v=Values;$s=$v.AutoBootState|ConvertFrom-Json;$s.phase='disabled';$s|Add-Member NoteProperty disabled_reason 'model fallback'
$v.AutoBootState=ConvertTo-Json -InputObject $s -Depth 6 -Compress;$v.Mode=0;$v.AutoBootEnabled=0
$r=Get-UnlockStatusModel $v $boot $now
Check ($r.level -eq 'attention' -and $r.title -like '*OFF*' -and $r.boot_unlock_acknowledged -and -not $r.next_full_boot_ticket_present -and -not $r.monitor_healthy) 'fallback preserves historical acknowledgement and clearly shows automatic mode off'
Check ($r.disabled_reason -eq 'model fallback') 'viewer includes the actual recorded fallback reason'
$v=Values;$v.Remove('BootMonitorStatus');$r=Get-UnlockStatusModel $v $boot $now
Check ($r.level -eq 'attention' -and -not $r.monitor_healthy) 'old r3 without a heartbeat does not receive a fresh health claim'
$v=Values;$v.AutoBootState='broken';$r=Get-UnlockStatusModel $v $boot $now
Check ($r.level -eq 'unknown' -and -not $r.next_full_boot_ticket_present) 'malformed state fails closed without any recovery action'
$r=Get-UnlockStatusModel @{} $boot $now
Check ($r.level -eq 'unknown' -and -not $r.boot_unlock_acknowledged) 'missing installation is an unknown status'
$v=Values;$r=Get-UnlockStatusModel $v $boot.AddHours(1) $now.AddHours(1)
Check (-not $r.boot_unlock_acknowledged -and -not $r.monitor_healthy) 'previous boot acknowledgement cannot confirm a new boot'
$culture=[Threading.Thread]::CurrentThread.CurrentCulture
try{
    foreach($name in @('de-CH','en-US')){
        [Threading.Thread]::CurrentThread.CurrentCulture=[cultureinfo]::GetCultureInfo($name)
        foreach($date in @($now,$now.ToString('o'),[datetimeoffset]::new($now))){
            Check ((ConvertTo-StatusUtc $date) -eq $now) ('viewer accepts explicit timestamp under '+$name)
        }
        $r=Get-UnlockStatusModel (Values) $boot $now
        Check ($r.level -eq 'confirmed') ('native JSON conversion works under '+$name)
    }
}finally{[Threading.Thread]::CurrentThread.CurrentCulture=$culture}
Denied {ConvertTo-StatusUtc '11/27/2026 20:24:34'} 'locale display date is refused'
Denied {ConvertTo-StatusUtc ([datetime]::SpecifyKind($now,[DateTimeKind]::Unspecified))} 'ambiguous typed date is refused'

$viewer='E:\Reviewed Folder\Show-UnlockStatus.ps1';$exe='C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
$text=New-StatusTaskXml 'S-1-5-21-1-2-3-1001' $exe $viewer
$xml=[xml]::new();$xml.XmlResolver=$null;$xml.LoadXml($text)
$ns=[Xml.XmlNamespaceManager]::new($xml.NameTable);$ns.AddNamespace('t','http://schemas.microsoft.com/windows/2004/02/mit/task')
Check ($xml.SelectSingleNode('/t:Task/t:Triggers/t:LogonTrigger/t:Delay',$ns).InnerText -eq 'PT3M') 'optional user task waits three minutes after login'
Check (($xml.SelectSingleNode('/t:Task/t:Triggers/t:LogonTrigger',$ns).ChildNodes|ForEach-Object {$_.LocalName}) -join ',' -eq 'Enabled,UserId,Delay') 'logon trigger child order matches the Microsoft schema'
Check ($xml.SelectSingleNode('/t:Task/t:Principals/t:Principal/t:LogonType',$ns).InnerText -eq 'InteractiveToken') 'optional visible task uses the user interactive session'
Check ($xml.SelectSingleNode('/t:Task/t:Principals/t:Principal/t:RunLevel',$ns).InnerText -eq 'LeastPrivilege') 'optional visible task does not request elevation'
Check ($xml.SelectSingleNode('/t:Task/t:Actions/t:Exec/t:Arguments',$ns).InnerText -ceq ('-NoProfile -ExecutionPolicy Bypass -WindowStyle Normal -File "'+$viewer+'" -Window')) 'visible task quotes reviewed viewer path and requests a window'
Check (@($xml.SelectNodes('/t:Task/t:Triggers/*',$ns)).Count -eq 1 -and @($xml.SelectNodes('/t:Task/t:Actions/*',$ns)).Count -eq 1) 'optional task has one logon trigger and one viewer action'
Denied {New-StatusTaskXml 'S-1-5-18' $exe $viewer} 'viewer task cannot be prepared as SYSTEM'
Denied {New-StatusTaskXml 'S-1-5-21-1-2-3-1001' $exe 'relative.ps1'} 'relative task script path is refused'
Denied {New-StatusTaskXml 'S-1-5-21-1-2-3-1001' $exe 'E:\bad" -Action Arm.ps1'} 'quote injection in task script path is refused'
foreach($ast in $asts){
    $text=$ast.Extent.Text
    Check ($text -notmatch '(?im)^\s*(Register|Start|Stop|Enable|Disable|Unregister)-ScheduledTask\b') 'viewer/preview entry point never changes a task'
    Check ($text -notmatch '(?im)^\s*(New|Set|Remove)-ItemProperty\b|Get-PnpDevice|nvidia-smi|mmapeak|UnlockAttempt-Control') 'viewer/preview never writes registry, queries GPU or invokes a controller'
}
Write-Output ('Status viewer model: '+$script:checks+' checks passed; no registry, task, GPU or window action.')
