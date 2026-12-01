# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$script:UaKit=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$script:UaWorkspace=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$script:UaRuntime=Join-Path $script:UaWorkspace 'build/uefi-runtime'
$script:UaProtected='C:\ProgramData\GA104-UR4'
$script:UaTask='GA104-UR4-BootMonitor'
function Get-UaHash([string]$Path){(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()}
function Initialize-Ua {
 $manifest=Get-Content -LiteralPath (Join-Path $script:UaKit 'MANIFEST.json') -Raw | ConvertFrom-Json
 if($manifest.schema -ne 1 -or $manifest.purpose -cne 'UR4 INTEGRATED INTERNAL AUTOMATIC UNLOCK'){throw 'Wrong UR4 manifest.'}
 foreach($entry in $manifest.files){
  $path=[IO.Path]::GetFullPath((Join-Path $script:UaKit $entry.path))
  if(-not $path.StartsWith($script:UaKit+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or
    (Get-Item -LiteralPath $path -Force).Length -ne $entry.bytes -or (Get-UaHash $path) -cne $entry.sha256){throw "UR4 file differs: $($entry.path)"}
 }
 if(-not ('Ur4R3.Protocol' -as [type])){Add-Type -Path @((Join-Path $PSScriptRoot 'Firmware.cs'),(Join-Path $PSScriptRoot 'Protocol.cs'))}
 . (Join-Path $PSScriptRoot 'Identity.ps1')
 foreach($name in @('Convert-GuGuid','Get-Gu970ExpectedPartitions','Convert-Gu970Partition','Get-Gu970Disk','Get-UaIdentity')){
  Set-Item -Path ('Function:script:'+$name) -Value (Get-Item -Path ('Function:'+$name)).ScriptBlock
 }
}
function Assert-UaAdmin {
 $p=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
 if(-not $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Administrator PowerShell required. No installation started.'}
}
function Save-UaJson([string]$Path,$Value){
 $bytes=[Text.UTF8Encoding]::new($false).GetBytes((ConvertTo-Json -InputObject $Value -Depth 20)+[Environment]::NewLine)
 $file=[IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
 try{$file.Write($bytes,0,$bytes.Length);$file.Flush($true)}finally{$file.Dispose()}
}
function New-UaFirmware { [Ur4R3.FirmwareSession]::new() }
function Convert-UaVariable($Value){[ordered]@{exists=$Value.Exists;attributes=$Value.Attributes;base64=[Convert]::ToBase64String($Value.Data)}}
function Assert-UaVariable($Value,$Before){
 if($Value.Exists -ne $Before.exists -or $Value.Attributes -ne $Before.attributes -or -not [Ur4R3.Protocol]::Same($Value.Data,[Convert]::FromBase64String($Before.base64))){throw 'Firmware baseline changed.'}
}
function Get-UaReadiness {
 . (Join-Path $PSScriptRoot 'StateReader.ps1')
 $state=Get-Ur3State;Assert-Ur3Inert $state
 if($state.code_integrity.test_signing_effective -or $state.secure_boot.UEFISecureBootEnabled.value -ne 0 -or $null -ne $state.parameters -or @($state.drivers).Count -or @($state.unlock_tasks).Count){throw 'Windows must be healthy, test signing OFF, Secure Boot OFF, no experimental Windows route.'}
 $power=Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Control\Power' -Name HibernateEnabled
 if($power.HibernateEnabled -ne 0){throw 'UR4 requires the already-established hibernation-disabled full-boot policy.'}
 $driver='C:\Windows\System32\DriverStore\FileRepository\nvtfsi.inf_amd64_a9f45ac1e5edde2a\nvlddmkm.sys'
 if((Get-UaHash $driver) -cne 'db407b964c11441642a1642a0922c35990de974c267a08537c3432765365f84b' -or
    (Get-UaHash 'C:\Windows\INF\oem74.inf') -cne '4e8054d93b8b51ceb5a012d86d16df4af1bff1c7388ef68c11488eae993be419'){throw 'Pinned NVIDIA driver/INF changed.'}
 $state
}
function Get-UaWindowsLoader([string]$Receipt){
 $path='\\?\Volume{22222222-2222-4222-8222-222222222222}\EFI\Microsoft\Boot\bootmgfw.efi'
 $copy=Join-Path $Receipt 'WINDOWS-BOOTMGFW-COPY.efi'
 [IO.File]::WriteAllBytes($copy,[IO.File]::ReadAllBytes($path))
 $sig=Get-AuthenticodeSignature -LiteralPath $copy
 if($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'Microsoft'){throw 'Original Windows ESP loader signature failed.'}
 [ordered]@{sha256=(Get-UaHash $copy);signer=$sig.SignerCertificate.Subject}
}
function Copy-UaPayload {
 $root='\\?\Volume{11111111-1111-4111-8111-111111111111}\EFI\GA104\UR4'
 if([IO.Directory]::Exists($root)){throw 'UR4 payload directory exists. Inspect partial state instead of overwriting.'}
 [IO.Directory]::CreateDirectory((Join-Path $root 'ASSETS')) | Out-Null
 $manifest=Get-Content -LiteralPath (Join-Path $script:UaKit 'MANIFEST.json') -Raw | ConvertFrom-Json
 foreach($entry in @($manifest.files | Where-Object {$_.path.StartsWith('payload/')})){
  $relative=$entry.path.Substring(8);$source=Join-Path $script:UaKit $entry.path
  $target=Join-Path $root $relative;$data=[IO.File]::ReadAllBytes($source)
  $file=[IO.File]::Open($target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
  try{$file.Write($data,0,$data.Length);$file.Flush($true)}finally{$file.Dispose()}
  if(-not [Ur4R3.Protocol]::Same($data,[IO.File]::ReadAllBytes($target))){throw 'ESP payload readback differs.'}
 }
 [ordered]@{root=$root;efi_sha256=(Get-UaHash (Join-Path $script:UaKit 'payload/GA104-UR4.efi'))}
}
function Get-UaTaskXml {
 $exe=[Security.SecurityElement]::Escape('C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe')
 $root=[Security.SecurityElement]::Escape($script:UaProtected)
 @"
<Task version="1.3" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
<RegistrationInfo><Description>GA104 UR4 boot proof and seven-attempt healthy renewal</Description></RegistrationInfo>
<Triggers><BootTrigger><Enabled>true</Enabled></BootTrigger></Triggers>
<Principals><Principal id="System"><UserId>S-1-5-18</UserId><RunLevel>HighestAvailable</RunLevel></Principal></Principals>
<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>true</StartWhenAvailable><AllowStartOnDemand>false</AllowStartOnDemand><Enabled>true</Enabled><Hidden>true</Hidden><ExecutionTimeLimit>PT5M</ExecutionTimeLimit></Settings>
<Actions Context="System"><Exec><Command>$exe</Command><Arguments>-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$root\BootMonitor.ps1"</Arguments><WorkingDirectory>$root</WorkingDirectory></Exec></Actions>
</Task>
"@
}
function Get-UaXmlBool($Node,[string]$Name,[bool]$Default){
 $child=$Node.SelectSingleNode('*[local-name()="'+$Name+'"]');if($null -eq $child){return $Default};[Xml.XmlConvert]::ToBoolean($child.InnerText)
}
function Assert-UaTaskXml([string]$Text,[switch]$AllowDisabled){
 [xml]$xml=$Text;$task=$xml.Task
 $settingsNode=$xml.DocumentElement.SelectSingleNode('*[local-name()="Settings"]')
 $bootNode=$xml.DocumentElement.SelectSingleNode('*[local-name()="Triggers"]/*[local-name()="BootTrigger"]')
 $logonNode=$xml.DocumentElement.SelectSingleNode('*[local-name()="Principals"]/*[local-name()="Principal"]/*[local-name()="LogonType"]')
 $principal=$task.Principals.Principal
 $sid=if([string]$principal.UserId -match '^S-1-') {[string]$principal.UserId}else{([Security.Principal.NTAccount]::new([string]$principal.UserId)).Translate([Security.Principal.SecurityIdentifier]).Value}
 # SYSTEM has effective service-account logon without an XML LogonType node.
 # ServiceAccount is a COM enum, not an allowed task-schema string.
 if($sid -ne 'S-1-5-18' -or $null -ne $logonNode -or [string]$principal.RunLevel -cne 'HighestAvailable' -or
   @($task.Triggers.ChildNodes | Where-Object NodeType -eq Element).Count -ne 1 -or $null -eq $task.Triggers.BootTrigger -or
   @($task.Actions.ChildNodes | Where-Object NodeType -eq Element).Count -ne 1 -or
   [string]$task.Actions.Exec.Command -ine 'C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe' -or
   [string]$task.Actions.Exec.Arguments -cne ('-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "'+$script:UaProtected+'\BootMonitor.ps1"') -or
   [string]$task.Actions.Exec.WorkingDirectory -ine $script:UaProtected -or [string]$task.Settings.MultipleInstancesPolicy -cne 'IgnoreNew' -or
   [string]$task.Settings.AllowStartOnDemand -cne 'false'){throw 'Task identity/action/geometry differs.'}
 if(-not $AllowDisabled -and (-not (Get-UaXmlBool $settingsNode 'Enabled' $true) -or -not (Get-UaXmlBool $bootNode 'Enabled' $true))){throw 'Boot monitor is disabled.'}
 $delay=$bootNode.SelectSingleNode('*[local-name()="Delay"]')
 if($null -ne $delay -and [Xml.XmlConvert]::ToTimeSpan($delay.InnerText).Ticks -ne 0){throw 'Early boot trigger must not be delayed.'}
}
function Install-UaTask([string]$Request){
 if(Test-Path -LiteralPath $script:UaProtected){throw 'Protected UR4 directory already exists.'}
 if(Get-ScheduledTask -TaskName $script:UaTask -ErrorAction SilentlyContinue){throw 'UR4 task already exists.'}
 New-Item -ItemType Directory -Path $script:UaProtected | Out-Null
 $acl=[Security.AccessControl.DirectorySecurity]::new();$acl.SetSecurityDescriptorSddlForm('O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)')
 Set-Acl -LiteralPath $script:UaProtected -AclObject $acl
 foreach($name in @('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1')){
  Copy-UaProtectedFile (Join-Path $PSScriptRoot $name) (Join-Path $script:UaProtected $name) $false
 }
 Copy-UaProtectedFile $Request (Join-Path $script:UaProtected 'INSTALL.json') $false
 $public=Join-Path $script:UaProtected 'public';New-Item -ItemType Directory -Path $public | Out-Null
 $publicAcl=[Security.AccessControl.DirectorySecurity]::new();$publicAcl.SetSecurityDescriptorSddlForm('O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)')
 Set-Acl -LiteralPath $public -AclObject $publicAcl
 Copy-UaProtectedFile $Request (Join-Path $public 'INSTALL.json') $true
 Assert-UaProtection # Must pass BEFORE registering a SYSTEM task.
 $taskXml=Get-UaTaskXml;Assert-UaTaskXml $taskXml
 Register-ScheduledTask -TaskName $script:UaTask -Xml $taskXml -ErrorAction Stop | Out-Null
 $service=New-Object -ComObject 'Schedule.Service';$service.Connect();$registered=$service.GetFolder('\').GetTask($script:UaTask)
 $registered.SetSecurityDescriptor('O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)',0)
 Assert-UaTaskXml $registered.Xml
 Assert-UaTaskSddl ($registered.GetSecurityDescriptor(5))
 Assert-UaProtection
}
function Copy-UaProtectedFile([string]$Source,[string]$Target,[bool]$Public){
 # Stream new bytes instead of copying source ACLs from the workspace.
 $bytes=[IO.File]::ReadAllBytes($Source)
 $stream=[IO.File]::Open($Target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
 try{$stream.Write($bytes,0,$bytes.Length);$stream.Flush($true)}finally{$stream.Dispose()}
 $acl=[Security.AccessControl.FileSecurity]::new()
 $sddl=if($Public){'O:BAG:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;0x1200a9;;;BU)'}else{'O:BAG:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)'}
 $acl.SetSecurityDescriptorSddlForm($sddl);Set-Acl -LiteralPath $Target -AclObject $acl
 if(-not [Ur4R3.Protocol]::Same($bytes,[IO.File]::ReadAllBytes($Target))){throw 'Protected file readback differs.'}
}
function Assert-UaTaskSddl([string]$Sddl){
 $security=[Security.AccessControl.RawSecurityDescriptor]::new($Sddl)
 if($security.Owner.Value -notin @('S-1-5-18','S-1-5-32-544')){throw 'Task owner differs.'}
 $masks=@{'S-1-5-18'=[long]0;'S-1-5-32-544'=[long]0}
 foreach($ace in $security.DiscretionaryAcl){
  if($ace.AceType -ne [Security.AccessControl.AceType]::AccessAllowed -or $ace.SecurityIdentifier.Value -notin @('S-1-5-18','S-1-5-32-544')){throw 'Task ACL grants an unexpected principal or denies access.'}
  # Scheduler can add a second, narrower Allow ACE for the task principal.
  # Allow ACEs accumulate; a duplicate read/execute ACE never removes full
  # rights already supplied by another ACE or SYSTEM's Administrators group.
  $bits=[BitConverter]::ToUInt32([BitConverter]::GetBytes([int]$ace.AccessMask),0)
  if(([int]$ace.AceFlags -band [int][Security.AccessControl.AceFlags]::InheritOnly) -eq 0){$masks[$ace.SecurityIdentifier.Value]=[long]$masks[$ace.SecurityIdentifier.Value] -bor [long]$bits}
 }
 $admin=$masks['S-1-5-32-544'];$system=$masks['S-1-5-18'] -bor $admin
 foreach($mask in @($admin,$system)){
  if(($mask -band 0x10000000) -eq 0 -and ($mask -band 0x000f01ff) -ne 0x000f01ff){throw 'Task SYSTEM/Administrators effective rights are insufficient.'}
 }
}
function Assert-UaProtection {
 $dir=Get-Item -LiteralPath $script:UaProtected -Force
 if($dir.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Protected root is a reparse point.'}
 if(-not (Get-Acl -LiteralPath $script:UaProtected).AreAccessRulesProtected){throw 'Protected root still inherits parent permissions.'}
 foreach($path in @($script:UaProtected)+@(Get-ChildItem -LiteralPath $script:UaProtected -File | Select-Object -ExpandProperty FullName)){
  $acl=Get-Acl -LiteralPath $path
  Assert-UaAclObject $acl ($path -ieq $script:UaProtected)
 }
 $public=Join-Path $script:UaProtected 'public'
 if((Get-Item -LiteralPath $public -Force).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Status directory is a reparse point.'}
 Assert-UaStatusAcl (Get-Acl -LiteralPath $public)
 foreach($file in @(Get-ChildItem -LiteralPath $public -File)){Assert-UaStatusAcl (Get-Acl -LiteralPath $file.FullName)}
}
function Assert-UaStatusAcl($Acl){
 if($Acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin @('S-1-5-18','S-1-5-32-544')){throw 'Status owner differs.'}
 $seen=@{}
 foreach($rule in $Acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
  $sid=$rule.IdentityReference.Value
  if($rule.AccessControlType -ne 'Allow'){throw 'Unexpected status deny rule.'}
  if($sid -eq 'S-1-5-32-545'){
   if([int]$rule.FileSystemRights -ne 0x1200a9){throw 'Status users have different rights.'}
  }elseif($sid -in @('S-1-5-18','S-1-5-32-544')){
   if(($rule.FileSystemRights -band [Security.AccessControl.FileSystemRights]::FullControl) -ne [Security.AccessControl.FileSystemRights]::FullControl){throw 'Status administrator rights differ.'}
  }else{throw 'Unexpected status principal.'}
  $seen[$sid]=$true
 }
 foreach($sid in @('S-1-5-18','S-1-5-32-544','S-1-5-32-545')){if(-not $seen.ContainsKey($sid)){throw 'Status principal missing.'}}
}
function Assert-UaAclObject($Acl,[bool]$IsRoot){
 if($IsRoot -and -not $Acl.AreAccessRulesProtected){throw 'Protected root inherits parent permissions.'}
 if($Acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin @('S-1-5-32-544','S-1-5-18')){throw 'Protected owner differs.'}
 $seen=@{}
 foreach($rule in $Acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
  $sid=$rule.IdentityReference.Value
  if($sid -notin @('S-1-5-32-544','S-1-5-18') -or $rule.AccessControlType -ne 'Allow' -or
     ($rule.FileSystemRights -band [Security.AccessControl.FileSystemRights]::FullControl) -ne [Security.AccessControl.FileSystemRights]::FullControl){throw 'Protected ACL differs.'}
  $seen[$sid]=$true
 }
 if(-not $seen.ContainsKey('S-1-5-18') -or -not $seen.ContainsKey('S-1-5-32-544')){throw 'SYSTEM/Administrators full control is missing.'}
}
function Stop-UaTask {
 $task=Get-ScheduledTask -TaskName $script:UaTask -ErrorAction SilentlyContinue
 if($null -ne $task){
  Assert-UaTaskXml (Export-ScheduledTask -TaskName $script:UaTask) -AllowDisabled
  Disable-ScheduledTask -TaskName $script:UaTask | Out-Null
  if($task.State -eq 'Running'){Stop-ScheduledTask -TaskName $script:UaTask -ErrorAction Stop}
  $deadline=[DateTime]::UtcNow.AddSeconds(30)
  while((Get-ScheduledTask -TaskName $script:UaTask).State -eq 'Running'){
   if([DateTime]::UtcNow -ge $deadline){throw 'Monitor did not stop; recovery stays halted.'};Start-Sleep -Milliseconds 100
  }
 }
}
function Invoke-UaInstall {
 Assert-UaAdmin
 $identity=Get-UaIdentity;$state=Get-UaReadiness
 if(Test-Path -LiteralPath $script:UaRuntime){throw 'UR4 runtime receipt exists; inspect instead of reinstalling.'}
 $fw=New-UaFirmware
 try{
  $globalGuid=[Ur4R3.Protocol]::Global;$vendor=[Ur4R3.Protocol]::Vendor
  $order=$fw.Read('BootOrder',$globalGuid);$current=$fw.Read('BootCurrent',$globalGuid);$next=$fw.Read('BootNext',$globalGuid)
  if(-not $order.Exists -or $order.Attributes -ne 7 -or $order.Data.Length%2 -or $order.Data.Length -lt 2 -or $next.Exists -or -not $current.Exists -or $current.Data.Length -ne 2){throw 'Invalid boot state or pending BootNext.'}
  if($fw.Read('GuUr4Policy',$vendor).Exists){throw 'UR4 policy already exists. Never reset a live retry journal.'}
  $references=@([BitConverter]::ToUInt16($current.Data,0));for($i=0;$i -lt $order.Data.Length;$i+=2){$references += [BitConverter]::ToUInt16($order.Data,$i)}
  $entry=$null;$id=[uint16]0
  for($candidate=0x7300;$candidate -le 0x73ff;$candidate++){$name='Boot{0:X4}' -f $candidate;if($candidate -notin $references -and -not $fw.Read($name,$globalGuid).Exists){$entry=$name;$id=[uint16]$candidate;break}}
  if(-not $entry){throw 'No unused UR4 boot entry.'}
  New-Item -ItemType Directory -Path $script:UaRuntime | Out-Null
  Save-UaJson (Join-Path $script:UaRuntime 'IDENTITY-BEFORE.json') $identity;Save-UaJson (Join-Path $script:UaRuntime 'WINDOWS-BEFORE.json') $state
  $loader=Get-UaWindowsLoader $script:UaRuntime;$payload=Copy-UaPayload
  $session=[guid]::NewGuid();$option=[Ur4R3.Protocol]::LoadOption($session,[uint32]$identity.partition.number);$bank=[Ur4R3.Protocol]::NewBank($session)
  $request=[ordered]@{schema=1;utc=[DateTime]::UtcNow.ToString('o');preboot_boot_utc=$state.boot_utc;session=$session.ToString('D');
   entry=$entry;entry_id=$id;source_partition_number=$identity.partition.number;option_base64=[Convert]::ToBase64String($option);
   policy_base64=[Convert]::ToBase64String($bank);boot_order_before=(Convert-UaVariable $order);loader=$loader;payload=$payload;
   task=$script:UaTask;protected_root=$script:UaProtected;max_attempts=7;test_signing_change=$false;driver_change=$false;
   worker_hashes=@('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1') | ForEach-Object {[ordered]@{name=$_;sha256=(Get-UaHash (Join-Path $PSScriptRoot $_))}}}
  $path=Join-Path $script:UaRuntime 'INSTALL.json';Save-UaJson $path $request
  Install-UaTask $path
  Get-UaIdentity | Out-Null;Assert-UaVariable ($fw.Read('BootOrder',$globalGuid)) $request.boot_order_before
  if($fw.Read($entry,$globalGuid).Exists -or $fw.Read('GuUr4Policy',$vendor).Exists -or $fw.Read('BootNext',$globalGuid).Exists){throw 'Firmware state changed before enrollment.'}
  $fw.Write($entry,$globalGuid,$option,7)
  $fw.Write('GuUr4Policy',$vendor,$bank,7)
  Assert-UaVariable ($fw.Read('BootOrder',$globalGuid)) $request.boot_order_before
  [byte[]]$newOrder=[byte[]]([BitConverter]::GetBytes($id)+$order.Data)
  $fw.Write('BootOrder',$globalGuid,$newOrder,7)
  $result=[ordered]@{result='PASS_UR4_INSTALLED_SEVEN_ATTEMPTS';entry=$entry;max_attempts=7;used=0;remaining=7;session=$session.ToString('D');automatic_unlock_enabled=$true;
   boot_order_base64=[Convert]::ToBase64String($newOrder);receipt=$script:UaRuntime;next='Operator full shutdown, power on without USB; let healthy Windows reach three minutes, then collect and measure MMA.'}
  Save-UaJson (Join-Path $script:UaRuntime 'INSTALL-RESULT.json') $result;$result
 }catch{
  if(Test-Path -LiteralPath $script:UaRuntime){Save-UaJson (Join-Path $script:UaRuntime 'INSTALL-FAILURE.json') ([ordered]@{error=[string]$_;utc=[DateTime]::UtcNow.ToString('o');partial_state_possible=$true;automatic_retry=$false})}
  throw
 }finally{$fw.Dispose()}
}
function Get-UaProtectedRequest {
 Assert-UaProtection
 $request=Get-Content -LiteralPath (Join-Path $script:UaProtected 'INSTALL.json') -Raw | ConvertFrom-Json
 foreach($pin in $request.worker_hashes){
  if($pin.name -notin @('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1') -or
      (Get-UaHash (Join-Path $script:UaProtected $pin.name)) -cne $pin.sha256){throw 'Protected worker hash mismatch.'}
 }
 if(@($request.worker_hashes).Count -ne 4){throw 'Worker hash coverage differs.'}
 if($request.entry -cne ('Boot{0:X4}' -f [int]$request.entry_id) -or $request.entry_id -lt 0x7300 -or $request.entry_id -gt 0x73ff -or
    -not [Ur4R3.Protocol]::Same([Convert]::FromBase64String($request.option_base64),[Ur4R3.Protocol]::LoadOption([guid]$request.session,[uint32]$request.source_partition_number))){throw 'Protected enrollment identity differs.'}
 $request
}
function Get-UaTaskEvidence([switch]$AllowDisabled) {
 $xml=Export-ScheduledTask -TaskName $script:UaTask -ErrorAction Stop;Assert-UaTaskXml $xml -AllowDisabled:$AllowDisabled
 $service=New-Object -ComObject 'Schedule.Service';$service.Connect();$sddl=$service.GetFolder('\').GetTask($script:UaTask).GetSecurityDescriptor(5);Assert-UaTaskSddl $sddl
 [ordered]@{xml=$xml;sddl=$sddl;task=(Get-ScheduledTask -TaskName $script:UaTask | Select-Object TaskName,State);
  info=(Get-ScheduledTaskInfo -TaskName $script:UaTask | Select-Object LastRunTime,LastTaskResult,NumberOfMissedRuns)}
}
function Copy-UaBootCaptures([string]$Destination){
 $captures=Join-Path $script:UaProtected 'captures'
 if(Test-Path -LiteralPath $captures){New-Item -ItemType Directory -Path $Destination | Out-Null;Get-ChildItem -LiteralPath $captures -File -Filter '*.json' | Copy-Item -Destination $Destination}
}
function Get-UaLogEvidence($Proof,[string]$Destination){
 $name=[Ur4R3.Protocol]::LogName($Proof.Bank)
 $path='\\?\Volume{11111111-1111-4111-8111-111111111111}\EFI\GA104\UR4\'+$name+'\UNLOCK.TXT'
 try{
  [IO.File]::WriteAllBytes($Destination,[IO.File]::ReadAllBytes($path))
  [ordered]@{path=$path;bytes=(Get-Item -LiteralPath $Destination).Length;sha256=(Get-UaHash $Destination);
   exact_matches_firmware_digest=((Get-Item -LiteralPath $Destination).Length -eq $Proof.LogBytes -and (Get-UaHash $Destination) -ceq $Proof.LogHash)}
 }catch{[ordered]@{path=$path;exact_matches_firmware_digest=$false;error=[string]$_}}
}
function Invoke-UaCollect {
 Assert-UaAdmin;$request=Get-UaProtectedRequest
 $dir=Join-Path $script:UaRuntime ('collect-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'));New-Item -ItemType Directory -Path $dir | Out-Null
 $fw=New-UaFirmware
 try{
  $raw=[ordered]@{}
  foreach($name in @('GuUr4Policy','GuUr4BootGuard','GuUr4Receipt','GuUr4RouteTrace','BootCurrent','BootOrder','BootNext')){
   $namespace=if($name.StartsWith('Boot')){[Ur4R3.Protocol]::Global}else{[Ur4R3.Protocol]::Vendor}
   $raw[$name]=Convert-UaVariable ($fw.Read($name,$namespace))
  }
  Save-UaJson (Join-Path $dir 'FIRMWARE.json') $raw
  Copy-UaBootCaptures (Join-Path $dir 'monitor-captures')
  $identity=Get-UaIdentity;$state=Get-UaReadiness;$task=Get-UaTaskEvidence
  Save-UaJson (Join-Path $dir 'IDENTITY.json') $identity;Save-UaJson (Join-Path $dir 'WINDOWS.json') $state;Save-UaJson (Join-Path $dir 'TASK.json') $task
  $proof=$null;$proofError=$null;$bank=$null;$renewed=$false
  try{
   foreach($name in @('GuUr4Policy','GuUr4BootGuard','GuUr4Receipt')){
    $expected=if($name -ceq 'GuUr4BootGuard'){6}else{7};if(-not $raw[$name].exists -or $raw[$name].attributes -ne $expected){throw 'Missing live boot proof variables.'}
   }
   $bank=[Ur4R3.Protocol]::ReadBank([Convert]::FromBase64String($raw.GuUr4Policy.base64))
   $guard=[Convert]::FromBase64String($raw.GuUr4BootGuard.base64)
   $proof=[Ur4R3.Protocol]::ValidateProof($guard,$guard,[Convert]::FromBase64String($raw.GuUr4Receipt.base64),[guid]$request.session)
   $bootCurrent=[Convert]::FromBase64String($raw.BootCurrent.base64)
   if(-not $raw.BootCurrent.exists -or $raw.BootCurrent.attributes -ne 6 -or $bootCurrent.Length -ne 2 -or [BitConverter]::ToUInt16($bootCurrent,0) -ne $request.entry_id -or ([DateTime]$state.boot_utc).ToUniversalTime() -le ([DateTime]$request.utc).ToUniversalTime()){throw 'Current Windows boot is not the enrolled handoff.'}
   $renewed=$bank.Enabled -eq 1 -and $bank.Outcome -eq 4 -and $bank.Session -eq [guid]$request.session -and $bank.Epoch -eq ($proof.Epoch+1) -and
     $bank.Used -eq 0 -and $bank.LastAckAttempt -eq $proof.Attempt -and $bank.LastAckBoot -eq ([DateTime]$state.boot_utc).ToUniversalTime().ToFileTimeUtc()
   $same=[Ur4R3.Protocol]::Same([Convert]::FromBase64String($raw.GuUr4Policy.base64),$guard)
   $disabled=[Ur4R3.Protocol]::Same([Convert]::FromBase64String($raw.GuUr4Policy.base64),[Ur4R3.Protocol]::Disable($guard))
   if(-not $renewed -and -not $same -and -not $disabled){throw 'Live bank is neither the current success, its disable, nor its healthy acknowledgement.'}
  }catch{$proofError=[string]$_;$proof=$null}
  $log=if($null -ne $proof){Get-UaLogEvidence $proof (Join-Path $dir 'UNLOCK-RAW.TXT')}else{$null}
  $order=[Convert]::FromBase64String($raw.BootOrder.base64)
  $first=$raw.BootOrder.exists -and $order.Length -ge 2 -and [BitConverter]::ToUInt16($order,0) -eq $request.entry_id
  $result=[ordered]@{result=if($null -ne $proof){if($renewed){'PASS_CURRENT_EFI_ENGINE_HEALTHY_RENEWED'}elseif($bank.Enabled -eq 0){'PASS_CURRENT_EFI_ENGINE_ENROLLMENT_DISABLED'}else{'PASS_CURRENT_EFI_ENGINE_AWAITING_HEALTHY_ACK'}}else{'CURRENT_UNLOCK_NOT_PROVEN_BY_EFI_RECEIPTS'};
   utc=[DateTime]::UtcNow.ToString('o');boot_utc=$state.boot_utc;current_engine_cleanup_proof=($null -ne $proof);proof_error=$proofError;
   healthy_acknowledgement=$renewed;automatic_enrollment_enabled=($null -ne $bank -and $bank.Enabled -eq 1);remaining=if($null -ne $bank){7-$bank.Used}else{$null};default_entry_first=$first;
   automatic_next_route_queued=($raw.BootNext.exists -and $raw.BootNext.attributes -eq 7 -and [Ur4R3.Protocol]::Same([Convert]::FromBase64String($raw.BootNext.base64),[BitConverter]::GetBytes([uint16]$request.entry_id)));
   nvidia_problem=0;test_signing_effective=$false;log=$log;tensor_rate_measured=$false;receipt=$dir}
  Save-UaJson (Join-Path $dir 'RESULT.json') $result;$result
 }finally{$fw.Dispose()}
}
function Invoke-UaDisable {
 Assert-UaAdmin;$request=Get-UaProtectedRequest;$fw=New-UaFirmware
 try{
  # Disable before stopping the worker, then disable AGAIN after it has exited
  # to close a possible late healthy-acknowledgement write.
  for($pass=0;$pass -lt 2;$pass++){
   $value=$fw.Read('GuUr4Policy',[Ur4R3.Protocol]::Vendor)
   if(-not $value.Exists -or $value.Attributes -ne 7){throw 'Expected policy missing.'}
   $bank=[Ur4R3.Protocol]::ReadBank($value.Data);if($bank.Session -ne [guid]$request.session){throw 'Different policy session; nothing overwritten.'}
   $fw.Write('GuUr4Policy',[Ur4R3.Protocol]::Vendor,[Ur4R3.Protocol]::Disable($value.Data),7)
   Clear-BootNextRoute $fw $request
   if($pass -eq 0){Stop-UaTask}
  }
  $globalGuid=[Ur4R3.Protocol]::Global;$order=$fw.Read('BootOrder',$globalGuid)
  if(-not $order.Exists -or $order.Attributes -ne 7 -or $order.Data.Length%2){throw 'Invalid current BootOrder; policy is disabled.'}
  $kept=[Collections.Generic.List[byte]]::new()
  for($i=0;$i -lt $order.Data.Length;$i+=2){if([BitConverter]::ToUInt16($order.Data,$i) -ne $request.entry_id){$kept.Add($order.Data[$i]);$kept.Add($order.Data[$i+1])}}
  if($kept.Count -lt 2){throw 'No alternate boot entry. Policy disabled; order retained.'}
  $identity=Get-UaIdentity;$entry=$fw.Read($request.entry,$globalGuid)
  if(-not $entry.Exists -or $entry.Attributes -ne 7 -or -not [Ur4R3.Protocol]::SameBootOption($entry.Data,[Convert]::FromBase64String($request.option_base64),[uint32]$identity.partition.number)){throw 'Entry differs; policy disabled, no order deletion.'}
  $latest=$fw.Read('BootOrder',$globalGuid)
  if(-not [Ur4R3.Protocol]::Same($order.Data,$latest.Data)){throw 'BootOrder changed during removal; policy remains disabled.'}
  $fw.Write('BootOrder',$globalGuid,$kept.ToArray(),7)
  # Leave unreferenced boot entry/payload/evidence intact; no stale baseline
  # restoration and no deletion of firmware-created entries such as Boot0005.
  [ordered]@{result='PASS_UR4_DISABLED_NORMAL_BOOT_ORDER';automatic_unlock_enabled=$false;current_other_boot_entries_preserved=$true;current_gpu_reset=$false}
 }finally{$fw.Dispose()}
}
