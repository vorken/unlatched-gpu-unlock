# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
param([Parameter(Mandatory=$true)][string]$OutputDirectory)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'Common.ps1')
. (Join-Path $PSScriptRoot 'BootMonitor.ps1')
. (Join-Path $PSScriptRoot 'Resume.ps1')
. (Join-Path $PSScriptRoot 'RouteFix.ps1')
Add-Type -Path @((Join-Path $PSScriptRoot 'Firmware.cs'),(Join-Path $PSScriptRoot 'Protocol.cs'))
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$script:Cases=[Collections.Generic.List[object]]::new()
$fixture=Join-Path $PSScriptRoot '../verification/auto-review'
$script:NativeBank=[IO.File]::ReadAllBytes((Join-Path $fixture 'BANK.bin'))
$script:NativeReceipt=[IO.File]::ReadAllBytes((Join-Path $fixture 'RECEIPT.bin'))
# Every firmware, disk, ESP, privilege, task/ACL, health, wait and protected-
# filesystem boundary is replaced BEFORE invoking the production actions.
function Assert-UaAdmin {if($script:Fault -ceq 'admin'){throw 'modeled missing admin'}}
function Get-UaIdentity {if($script:Fault -ceq 'identity'){throw 'modeled identity mismatch'};[ordered]@{partition=[ordered]@{number=$script:PartitionNumber};modeled=$true}}
function Get-UaReadiness {if($script:Fault -ceq 'readiness'){throw 'modeled unhealthy'};[ordered]@{boot_utc=$script:Boot.ToString('o');modeled=$true}}
function Get-UaWindowsLoader($Receipt){if($script:Fault -ceq 'loader'){throw 'modeled bad loader'};[ordered]@{sha256=if($script:Fault -ceq 'loader-changed'){'3'*64}else{'1'*64};signer='Microsoft modeled'}}
function Copy-UaPayload {if($script:Fault -ceq 'payload'){throw 'modeled bad payload'};[ordered]@{root='modeled';efi_sha256=('2'*64)}}
function Install-UaTask($Path){
 if($script:Fault -ceq 'task'){throw 'modeled task failure'}
 Assert-UaTaskXml (Get-UaTaskXml)
 $script:ProtectedRequest=Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json;$script:TaskInstalled++
}
function Get-UaProtectedRequest {$script:ProtectedRequest}
function Get-UaTaskEvidence {[ordered]@{modeled=$true}}
function Copy-UaBootCaptures($Destination) {}
function Get-UaLogEvidence($Proof,$Destination){[ordered]@{exact_matches_firmware_digest=$true;modeled=$true}}
function Stop-UaTask {
 $script:TaskStops++
 if($script:Fault -ceq 'late-ack'){
  $v=$script:Vars['GuUr4Policy'];$b=[Ur4R3.Protocol]::ReadBank($script:PreDisableBank)
  $v.Data=[Ur4R3.Protocol]::Acknowledge($script:PreDisableBank,[uint64]$script:Boot.ToFileTimeUtc(),$b.Attempt)
 }
 if($script:Fault -ceq 'stop-fail'){throw 'modeled stop failure'}
}
function Read-ModelVariable([string]$Name){
 if($script:Fault -ceq 'order-drift' -and $script:Writes.Count -ge 2 -and $Name -ceq 'BootOrder'){$script:Vars[$Name]=[Ur4R3.Variable]::new($true,7,[byte[]]@(9,0))}
 if($script:Vars.ContainsKey($Name)){$v=$script:Vars[$Name];return [Ur4R3.Variable]::new($v.Exists,$v.Attributes,[byte[]]$v.Data.Clone())}
 [Ur4R3.Variable]::new($false,0,[byte[]]@())
}
function New-UaFirmware {New-ModelFirmware}
function New-ModelFirmware {
 $m=[pscustomobject]@{}
 $m | Add-Member ScriptMethod Read {param($name,$namespace) Read-ModelVariable $name}
 $m | Add-Member ScriptMethod Write {
  param($name,$namespace,$data,$attrs)
  if($attrs -ne 7 -or $name -notin @('Boot7300','Boot7301','GuUr4Policy','BootOrder','BootNext')){throw 'Unexpected modeled firmware write'}
  $script:Writes.Add($name);$script:Vars[$name]=[Ur4R3.Variable]::new($true,$attrs,[byte[]]$data.Clone())
  if(($script:Fault -ceq 'entry-write' -and $name -ceq 'Boot7300') -or ($script:Fault -ceq 'policy-write' -and $name -ceq 'GuUr4Policy') -or ($script:Fault -ceq 'order-write' -and $name -ceq 'BootOrder')){throw 'modeled write/readback failure'}
  if($script:Fault -ceq 'next-write' -and $name -ceq 'BootNext'){throw 'modeled ambiguous next write'}
 }
 $m | Add-Member ScriptMethod Delete {
  param($name,$namespace)
  Assert ($name -ceq 'BootNext') 'Unexpected modeled delete';$script:Deletes.Add($name);$script:Vars.Remove($name)
 }
 $m | Add-Member ScriptMethod Dispose {$script:Disposals++}
 $m
}
function Read-BootRequest {$script:ProtectedRequest}
function Initialize-BootTypes($Request) {}
function New-BootFirmware {New-ModelFirmware}
function Read-BootTime {$script:Boot}
function Wait-BootHealthyAge($Boot){
 Assert (@($script:MonitorEvents | Where-Object Kind -eq CORE).Count -eq 1) 'Wait occurred before durable CORE proof'
 $script:Waited=$true
 if($script:Fault -ceq 'policy-changed-during-wait'){$script:Vars['GuUr4Policy'].Data=[Ur4R3.Protocol]::Disable($script:Vars['GuUr4Policy'].Data)}
 if($script:Fault -ceq 'crash-before-healthy'){throw 'modeled sudden restart before healthy acknowledgement'}
}
function Get-BootHealth($Boot){Assert $script:Waited 'Health before wait';[ordered]@{healthy=($script:Fault -cne 'unhealthy');state=[ordered]@{modeled=$true};error=$null}}
function Save-Monitor($Name,$Value){
 $kind=if($Name.EndsWith('-CORE.json')){'CORE'}elseif($Name.EndsWith('-RAW.json')){'RAW'}elseif($Name.EndsWith('-ACK.json')){'ACK'}else{'ERROR'}
 $script:MonitorEvents.Add([ordered]@{Kind=$kind;Value=$Value})
}
foreach($name in @('Assert-UaAdmin','Get-UaIdentity','Get-UaReadiness','Get-UaWindowsLoader','Copy-UaPayload','Install-UaTask','Get-UaProtectedRequest','Get-UaTaskEvidence','Copy-UaBootCaptures','Get-UaLogEvidence','Stop-UaTask','New-UaFirmware','Read-BootRequest','Initialize-BootTypes','New-BootFirmware','Read-BootTime','Wait-BootHealthyAge','Get-BootHealth','Save-Monitor')){
 if((Get-Command $name).CommandType -ne 'Function'){throw "Boundary mock missing: $name"}
}
function Assert($Value,[string]$Message){if(-not $Value){throw $Message}}
function Expect-Stop([scriptblock]$Action){$stopped=$false;try{& $Action | Out-Null}catch{$stopped=$true};Assert $stopped 'Expected refusal was absent'}
function New-Case([string]$Name,[scriptblock]$Body){
 $dir=Join-Path $OutputDirectory $Name;New-Item -ItemType Directory -Path $dir | Out-Null
 $script:CaseDir=$dir;$script:UaRuntime=Join-Path $dir 'runtime';$script:Fault='';$script:PartitionNumber=4;$script:TaskInstalled=0;$script:TaskStops=0;$script:Disposals=0
 $script:Boot=[DateTime]::Parse('2026-11-30T18:14:54.5Z').ToUniversalTime();$script:ProtectedRequest=$null
 $script:Writes=[Collections.Generic.List[string]]::new();$script:MonitorEvents=[Collections.Generic.List[object]]::new();$script:Waited=$false
 $script:Deletes=[Collections.Generic.List[string]]::new()
 $script:Vars=@{BootOrder=[Ur4R3.Variable]::new($true,7,[byte[]]@(0,0,2,0,3,0,4,0,5,0));BootCurrent=[Ur4R3.Variable]::new($true,6,[byte[]]@(0,0))}
 try{& $Body}catch{Save-UaJson (Join-Path $dir 'MODEL-FAILURE.json') ([ordered]@{error=[string]$_;monitor_events=@($script:MonitorEvents.ToArray())});throw}
 $script:Cases.Add([ordered]@{name=$Name;passed=$true;modeled_firmware_writes=@($script:Writes.ToArray())})
}
function Set-Crc([byte[]]$Data,[int]$Offset){[Array]::Clear($Data,$Offset,4);[Array]::Copy([BitConverter]::GetBytes([Ur4R3.Protocol]::Crc($Data)),0,$Data,$Offset,4)}
function Set-EngineBoot {
 $request=$script:ProtectedRequest;$script:Boot=([DateTime]$request.utc).ToUniversalTime().AddSeconds(30)
 $bank=[byte[]]$script:NativeBank.Clone();$receipt=[byte[]]$script:NativeReceipt.Clone()
 [Array]::Copy(([guid]$request.session).ToByteArray(),0,$bank,32,16);Set-Crc $bank 88
 [Array]::Copy(([guid]$request.session).ToByteArray(),0,$receipt,16,16);Set-Crc $receipt 168
 $script:Vars['GuUr4Policy']=[Ur4R3.Variable]::new($true,7,$bank)
 $script:Vars['GuUr4BootGuard']=[Ur4R3.Variable]::new($true,6,[byte[]]$bank.Clone())
 $script:Vars['GuUr4Receipt']=[Ur4R3.Variable]::new($true,7,$receipt)
 $script:Vars['BootCurrent']=[Ur4R3.Variable]::new($true,6,[BitConverter]::GetBytes([uint16]$request.entry_id))
}
New-Case 'install-complete' {
 $r=Invoke-UaInstall;Assert ($r.result -ceq 'PASS_UR4_INSTALLED_SEVEN_ATTEMPTS' -and $script:TaskInstalled -eq 1) 'Install failed'
 Assert (($script:Writes -join ',') -ceq 'Boot7300,GuUr4Policy,BootOrder') 'Enrollment order differs'
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Used -eq 0) 'Installer spent GPU attempt'
 Expect-Stop {Invoke-UaInstall};Assert ($script:Writes.Count -eq 3) 'Repeat install changed state'
}
foreach($fault in @('admin','identity','readiness','loader','payload','task')){
 $selected=$fault;New-Case ('install-refuse-'+$fault){$script:Fault=$selected;Expect-Stop {Invoke-UaInstall};Assert ($script:Writes.Count -eq 0) 'Early failure wrote firmware'}
}
New-Case 'install-existing-policy' {$script:Vars['GuUr4Policy']=[Ur4R3.Variable]::new($true,7,$script:NativeBank);Expect-Stop {Invoke-UaInstall};Assert ($script:Writes.Count -eq 0) 'Existing bank reset'}
New-Case 'install-pending-bootnext' {$script:Vars['BootNext']=[Ur4R3.Variable]::new($true,7,[byte[]]@(8,0));Expect-Stop {Invoke-UaInstall};Assert ($script:Writes.Count -eq 0) 'Foreign BootNext touched'}
New-Case 'install-renumbered-source' {$script:PartitionNumber=5;Invoke-UaInstall | Out-Null;Assert ($script:ProtectedRequest.source_partition_number -eq 5) 'Current partition number ignored'}
New-Case 'install-orphan-reference' {$script:Vars['BootOrder'].Data=[byte[]]@(0,0x73,0,0);$r=Invoke-UaInstall;Assert ($r.entry -ceq 'Boot7301') 'Orphan BootOrder reference reused'}
foreach($fault in @('entry-write','policy-write','order-write','order-drift')){
 $selected=$fault;New-Case ('install-partial-'+$fault){$script:Fault=$selected;Expect-Stop {Invoke-UaInstall};Assert (-not(Test-Path -LiteralPath (Join-Path $script:UaRuntime 'INSTALL-RESULT.json'))) 'Partial install reported success'}
}
New-Case 'worker-healthy-early-proof-and-renewal' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$before=$script:Writes.Count;Invoke-UaBootMonitor
 Assert (($script:MonitorEvents.Kind -join ',') -ceq 'RAW,CORE,ACK') 'Capture/ack sequence differs'
 Assert ($script:MonitorEvents[1].Value.current_boot_engine_cleanup_proof) 'Early proof absent'
 $b=[Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data);Assert ($b.Outcome -eq 4 -and $b.Used -eq 0 -and $b.Epoch -eq 2) 'Healthy boot did not renew seven'
 Assert ($script:Writes.Count -eq $before+2 -and $script:Writes[$before] -ceq 'BootNext' -and $script:Writes[$before+1] -ceq 'GuUr4Policy') 'Worker did not queue before bank renewal'
 $r=Invoke-UaCollect;Assert ($r.current_engine_cleanup_proof -and $r.healthy_acknowledgement -and $r.remaining -eq 7) 'Collector lost proof after renewal'
}
New-Case 'worker-no-double-renewal' {Invoke-UaInstall | Out-Null;Set-EngineBoot;Invoke-UaBootMonitor;$writes=$script:Writes.Count;Invoke-UaBootMonitor;Assert ($script:Writes.Count -eq $writes) 'Same boot renewed twice'}
New-Case 'worker-crash-before-healthy-retains-budget' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Fault='crash-before-healthy';$before=$script:Writes.Count
 Expect-Stop {Invoke-UaBootMonitor};Assert ($script:MonitorEvents[1].Value.current_boot_engine_cleanup_proof -and $script:Writes.Count -eq $before) 'Crash renewed or lost early proof'
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Used -eq 1) 'Crash returned spent budget'
}
New-Case 'worker-unhealthy-disables' {Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Fault='unhealthy';Invoke-UaBootMonitor;Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Enabled -eq 0) 'Unhealthy NVIDIA renewed'}
New-Case 'worker-stale-write-refuses' {Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Fault='policy-changed-during-wait';$before=$script:Writes.Count;Expect-Stop {Invoke-UaBootMonitor};Assert ($script:Writes.Count -eq $before) 'Worker overrode changed bank'}
foreach($fault in @('normal-boot','bad-guard','bad-receipt','old-session','returned-loader')){
 $selected=$fault;New-Case ('worker-proof-'+$fault){
  Invoke-UaInstall | Out-Null;Set-EngineBoot;$before=$script:Writes.Count
  switch($selected){
   'normal-boot' {$script:Vars['BootCurrent'].Data=[byte[]]@(0,0)}
   'bad-guard' {$script:Vars['GuUr4BootGuard'].Data[32]=$script:Vars['GuUr4BootGuard'].Data[32] -bxor 1}
   'bad-receipt' {$script:Vars['GuUr4Receipt'].Data[168]=$script:Vars['GuUr4Receipt'].Data[168] -bxor 1}
   'old-session' {$script:Vars['GuUr4Receipt'].Data[16]=$script:Vars['GuUr4Receipt'].Data[16] -bxor 1;Set-Crc $script:Vars['GuUr4Receipt'].Data 168}
   'returned-loader' {$script:Vars['GuUr4Receipt'].Data[8]=5;Set-Crc $script:Vars['GuUr4Receipt'].Data 168}
  }
  Invoke-UaBootMonitor;Assert (-not $script:MonitorEvents[1].Value.current_boot_engine_cleanup_proof -and $script:Writes.Count -eq $before) 'Bad proof renewed'
 }
}
New-Case 'collect-pending-current-proof' {Invoke-UaInstall | Out-Null;Set-EngineBoot;$r=Invoke-UaCollect;Assert ($r.current_engine_cleanup_proof -and -not $r.healthy_acknowledgement) 'Pending native proof rejected'}
New-Case 'collect-normal-later-boot-not-current-proof' {Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Vars['BootCurrent'].Data=[byte[]]@(0,0);$r=Invoke-UaCollect;Assert (-not $r.current_engine_cleanup_proof) 'Historical result accepted as current'}
New-Case 'disable-preserves-current-other-order' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Vars['BootOrder'].Data=[byte[]]@(0,0x73,5,0,2,0,0,0)
 $r=Invoke-UaDisable;Assert ($r.result -ceq 'PASS_UR4_DISABLED_NORMAL_BOOT_ORDER') 'Disable failed'
 Assert ([Ur4R3.Protocol]::Same($script:Vars['BootOrder'].Data,[byte[]]@(5,0,2,0,0,0))) 'Disable restored stale order/deleted foreign entries'
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Enabled -eq 0) 'Policy not disabled'
}
New-Case 'disable-late-ack-interleaving' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:PreDisableBank=[byte[]]$script:Vars['GuUr4Policy'].Data.Clone();$script:Fault='late-ack'
 Invoke-UaDisable | Out-Null;Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Enabled -eq 0) 'Late acknowledgement undid disable'
}
New-Case 'disable-stop-failure-stays-off' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Fault='stop-fail';Expect-Stop {Invoke-UaDisable}
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars['GuUr4Policy'].Data).Enabled -eq 0) 'Stop failure rearmed'
}
New-Case 'native-csharp-abi-and-negative-variants' {
 $s=[guid]'00000001-0002-0003-0405-060708090a0b';$proof=[Ur4R3.Protocol]::ValidateProof($script:NativeBank,$script:NativeBank,$script:NativeReceipt,$s)
 Assert ($proof.Attempt -eq 9 -and $proof.Bank.Used -eq 1) 'Native/C# ABI mismatch'
 for($i=0;$i -lt 176;$i++){$bad=[byte[]]$script:NativeReceipt.Clone();$bad[$i]=$bad[$i] -bxor 1;Expect-Stop {[Ur4R3.Protocol]::ValidateProof($script:NativeBank,$script:NativeBank,$bad,$s)}}
 $after=[Ur4R3.Protocol]::Acknowledge($script:NativeBank,1000,9);Assert ([Ur4R3.Protocol]::ReadBank($after).Epoch -eq 2) 'Ack model differs'
 Expect-Stop {[Ur4R3.Protocol]::Acknowledge($after,2000,9)}
 [IO.File]::WriteAllBytes((Join-Path (Split-Path $script:UaRuntime) 'load-option.bin'),[Ur4R3.Protocol]::LoadOption($s,4))
}
New-Case 'task-default-normalization-and-negative-variants' {
 $xml=Get-UaTaskXml;Assert-UaTaskXml $xml
 Assert-UaTaskXml ($xml.Replace('<Enabled>true</Enabled>',''))
 foreach($bad in @($xml.Replace('S-1-5-18','S-1-5-19'),$xml.Replace('BootTrigger','LogonTrigger'),$xml.Replace('-NoProfile','-Command'),$xml.Replace('<BootTrigger>','<BootTrigger><Delay>PT3M</Delay>'))){Expect-Stop {Assert-UaTaskXml $bad}}
}
New-Case 'protected-acl-positive-and-negative' {
 $sddl='O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)'
 $acl=[Security.AccessControl.DirectorySecurity]::new();$acl.SetSecurityDescriptorSddlForm($sddl);Assert-UaAclObject $acl $true
 foreach($bad in @('O:BAG:BAD:P','O:BAG:BAD:P(A;OICI;FA;;;SY)','O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FW;;;BU)')){
  $other=[Security.AccessControl.DirectorySecurity]::new();$other.SetSecurityDescriptorSddlForm($bad);Expect-Stop {Assert-UaAclObject $other $true}
 }
}
New-Case 'firmware-hint-normalization-only' {
 $s=[guid]::NewGuid();$a=[Ur4R3.Protocol]::LoadOption($s,4);$b=[Ur4R3.Protocol]::LoadOption($s,5)
 Assert ([Ur4R3.Protocol]::SameBootOption($b,$a,5)) 'Firmware hint renumbering refused'
 Assert (-not [Ur4R3.Protocol]::SameBootOption([Ur4R3.Protocol]::LoadOption([guid]::NewGuid(),5),$a,5)) 'Foreign enrollment accepted'
 Assert (-not [Ur4R3.Protocol]::SameBootOption([Ur4R3.Protocol]::LoadOption($s,99),$a,5)) 'Unknown hint accepted'
}
New-Case 'public-status-is-read-only' {
 $sddl='O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)'
 $acl=[Security.AccessControl.DirectorySecurity]::new();$acl.SetSecurityDescriptorSddlForm($sddl);Assert-UaStatusAcl $acl
 $bad=[Security.AccessControl.DirectorySecurity]::new();$bad.SetSecurityDescriptorSddlForm($sddl.Replace('0x1200a9','FA'));Expect-Stop {Assert-UaStatusAcl $bad}
}
New-Case 'task-security-exact-principals' {
 Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)'
 Assert-UaTaskSddl 'O:BAG:BAD:P(A;;0xf01ff;;;SY)(A;;0xf01ff;;;BA)'
 Expect-Stop {Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GR;;;BU)'}
 Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;SY)'
 Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GA;;;BA)(A;;GRGX;;;SY)'
 Expect-Stop {Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GRGX;;;SY)(A;;GRGX;;;BA)'}
 Expect-Stop {Assert-UaTaskSddl 'O:BAG:BAD:P(D;;GR;;;SY)(A;;GA;;;SY)(A;;GA;;;BA)'}
}
New-Case 'captured-scheduler-redundant-system-file-read' {
 $captured=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'fixtures/task-redundant-system-read.json') -Raw | ConvertFrom-Json
 Assert ($captured.sddl -ceq 'O:BAD:(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;SY)') 'Captured fixture changed'
 Assert-UaTaskSddl $captured.sddl
 Assert-UaTaskXml $captured.xml
}
New-Case 'protected-copy-bytes-and-explicit-acl' {
 function Set-Acl {param($LiteralPath,$AclObject) $script:CapturedAcl=$AclObject}
 Assert ((Get-Command Set-Acl).CommandType -eq 'Function') 'ACL boundary mock missing'
 $source=Join-Path $PSScriptRoot 'Protocol.cs';$private=Join-Path $script:CaseDir 'private.cs';$public=Join-Path $script:CaseDir 'public.cs'
 Copy-UaProtectedFile $source $private $false;Assert-UaAclObject $script:CapturedAcl $false
 Copy-UaProtectedFile $source $public $true;Assert-UaStatusAcl $script:CapturedAcl
 Assert ((Get-UaHash $private) -ceq (Get-UaHash $source)) 'Protected copy bytes differ'
 Expect-Stop {Copy-UaProtectedFile $source $private $false}
}
function Get-UaPartialState {
 if($script:Fault -ceq 'partial-acl'){Assert-UaTaskSddl 'O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GW;;;BU)'}
 [ordered]@{request=$script:OldRequest;task=[ordered]@{modeled=$true};payload_root='modeled';request_path=(Join-Path $script:UaRuntime 'INSTALL.json')}
}
function Update-UaPreparedFiles($Partial,$Path,$Receipt){
 Assert ($script:TaskStops -eq 1 -and $script:Writes.Count -eq 0) 'Replaced files before stopping task or after firmware enrollment'
 $script:Updates++;if($script:Fault -ceq 'update-fail'){throw 'modeled update failure'}
 $script:ProtectedRequest=Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json
 Assert ($script:ProtectedRequest.max_attempts -eq 7) 'Updated request is not seven'
}
function Enable-UaExistingTask {
 Assert ($script:Updates -eq 1 -and $script:Writes.Count -eq 0) 'Enabled before file update or after firmware writes'
 $script:Enables++;if($script:Fault -ceq 'enable-fail'){throw 'modeled enable failure'}
}
foreach($name in @('Get-UaPartialState','Update-UaPreparedFiles','Enable-UaExistingTask')){Assert ((Get-Command $name).CommandType -eq 'Function') 'Resume OS mock missing'}
function Set-PartialFive {
 $session=[guid]::NewGuid();$five=[Ur4R3.Protocol]::NewBank($session);[Array]::Copy([BitConverter]::GetBytes([uint32]5),0,$five,12,4);Set-Crc $five 88
 $script:OldRequest=[pscustomobject][ordered]@{schema=1;utc=[DateTime]::UtcNow.AddMinutes(-3).ToString('o');preboot_boot_utc=$script:Boot.ToString('o');session=$session.ToString('D');entry='Boot7300';entry_id=29440;
  source_partition_number=4;option_base64=[Convert]::ToBase64String([Ur4R3.Protocol]::LoadOption($session,4));policy_base64=[Convert]::ToBase64String($five);max_attempts=5;
  boot_order_before=(Convert-UaVariable $script:Vars.BootOrder);loader=[pscustomobject]@{sha256=('1'*64);signer='Microsoft modeled'};payload=[pscustomobject]@{efi_sha256=('1'*64)};worker_hashes=@()}
 New-Item -ItemType Directory -Path $script:UaRuntime | Out-Null;Save-UaJson (Join-Path $script:UaRuntime 'INSTALL.json') $script:OldRequest
 $script:OldRequestHash=Get-UaHash (Join-Path $script:UaRuntime 'INSTALL.json');$script:Updates=0;$script:Enables=0;$script:TaskInstalled=1
}
New-Case 'resume-seven-preserves-session-and-completed-steps' {
 Set-PartialFive;$r=Invoke-UaResumeSeven
 Assert ($r.result -ceq 'PASS_UR4_RESUMED_SEVEN_ATTEMPTS' -and $r.max_attempts -eq 7 -and $script:TaskInstalled -eq 1 -and $script:TaskStops -eq 1) 'Resume recreated or skipped stages'
 Assert (($script:Writes -join ',') -ceq 'Boot7300,GuUr4Policy,BootOrder') 'Resume enrollment order differs'
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars.GuUr4Policy.Data).Used -eq 0) 'Resume spent attempts'
 Assert ((Get-UaHash (Join-Path $script:UaRuntime 'INSTALL.json')) -ceq $script:OldRequestHash) 'Original five-attempt history overwritten'
 Assert ($r.session -ceq $script:OldRequest.session -and -not $r.task_acl_changed) 'Resume changed allocated session or task ACL'
}
foreach($fault in @('policy-present','entry-present','bootnext-present','order-changed','partial-acl','spent-blueprint')){
 $selected=$fault;New-Case ('resume-refuse-'+$fault){
  Set-PartialFive
  switch($selected){
   'policy-present' {$script:Vars['GuUr4Policy']=[Ur4R3.Variable]::new($true,7,$script:NativeBank)}
   'entry-present' {$script:Vars['Boot7300']=[Ur4R3.Variable]::new($true,7,[byte[]]@(1))}
   'bootnext-present' {$script:Vars['BootNext']=[Ur4R3.Variable]::new($true,7,[byte[]]@(3,0))}
   'order-changed' {$script:Vars['BootOrder'].Data=[byte[]]@(9,0)}
   'partial-acl' {$script:Fault='partial-acl'}
   'spent-blueprint' {$b=[Convert]::FromBase64String($script:OldRequest.policy_base64);$b[16]=1;Set-Crc $b 88;$script:OldRequest.policy_base64=[Convert]::ToBase64String($b)}
  }
  Expect-Stop {Invoke-UaResumeSeven};Assert ($script:Writes.Count -eq 0 -and $script:TaskStops -eq 0 -and $script:Updates -eq 0) 'Invalid partial state reached mutation'
 }
}
foreach($fault in @('update-fail','enable-fail','entry-write','policy-write','order-write')){
 $selected=$fault;New-Case ('resume-partial-'+$fault){Set-PartialFive;$script:Fault=$selected;Expect-Stop {Invoke-UaResumeSeven};Assert (-not(Test-Path -LiteralPath (Join-Path $script:UaRuntime 'INSTALL-RESULT.json'))) 'Partial resume reported success'}
}
foreach($fault in @('loader','loader-changed')){
 $selected=$fault;New-Case ('resume-refuse-'+$fault){
  Set-PartialFive;$script:Fault=$selected;Expect-Stop {Invoke-UaResumeSeven}
  Assert ($script:Writes.Count -eq 0 -and $script:TaskStops -eq 0 -and $script:Updates -eq 0) 'Bad Windows loader reached mutation'
 }
}
New-Case 'resume-file-replacement-backup-readback-and-no-overwrite' {
 $source=Join-Path $PSScriptRoot 'Protocol.cs';$target=Join-Path $script:CaseDir 'original.bin';$backup=Join-Path $script:CaseDir 'backup.bin'
 [IO.File]::WriteAllBytes($target,[byte[]]@(1,2,3))
 Replace-UaPreparedFile $source $target $backup $false $false
 Assert ((Get-UaHash $target) -ceq (Get-UaHash $source)) 'Replacement bytes differ'
 Assert ([Ur4R3.Protocol]::Same([IO.File]::ReadAllBytes($backup),[byte[]]@(1,2,3))) 'Backup did not preserve original'
 Expect-Stop {Replace-UaPreparedFile $source $target $backup $false $false}
 Assert ((Get-UaHash $target) -ceq (Get-UaHash $source) -and $script:Writes.Count -eq 0) 'Repeated replacement mutated state'
}
New-Case 'old-five-types-can-remain-loaded' {
 if(-not ('Ur4.Protocol' -as [type])){Add-Type -Path @((Join-Path $PSScriptRoot 'fixtures/legacy-five/Firmware.cs'),(Join-Path $PSScriptRoot 'fixtures/legacy-five/Protocol.cs'))}
 $s=[guid]::NewGuid();$old=[Ur4.Protocol]::NewBank($s);$new=[Ur4R3.Protocol]::UpgradeUnspentBlueprint($old,$s)
 Assert ([BitConverter]::ToUInt32($old,12) -eq 5 -and [BitConverter]::ToUInt32($new,12) -eq 7) 'Old type collision'
 Expect-Stop {[Ur4.Protocol]::ReadBank($new)};Expect-Stop {[Ur4R3.Protocol]::ReadBank($old)}
}
New-Case 'queue-foreign-override-preserved-no-renewal' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Vars.BootNext=[Ur4R3.Variable]::new($true,7,[byte[]]@(5,0));$before=$script:Writes.Count
 Expect-Stop {Invoke-UaBootMonitor};Assert ($script:Writes.Count -eq $before -and [Ur4R3.Protocol]::ReadBank($script:Vars.GuUr4Policy.Data).Used -eq 1) 'Foreign override caused a renewal'
}
New-Case 'queue-ambiguous-write-no-budget-renewal' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot;$script:Fault='next-write';$before=$script:Writes.Count
 Expect-Stop {Invoke-UaBootMonitor};Assert ($script:Writes.Count -eq $before+1 -and [Ur4R3.Protocol]::ReadBank($script:Vars.GuUr4Policy.Data).Used -eq 1) 'Failed queue replenished budget'
}
New-Case 'queue-last-spent-healthy-renews-only-after-route' {
 Invoke-UaInstall | Out-Null;Set-EngineBoot
 foreach($name in @('GuUr4Policy','GuUr4BootGuard')){$b=$script:Vars[$name].Data;$b[16]=7;$b[48]=15;Set-Crc $b 88}
 $r=$script:Vars.GuUr4Receipt.Data;$r[40]=15;Set-Crc $r 168;$before=$script:Writes.Count
 Invoke-UaBootMonitor;Assert (($script:Writes[$before..($script:Writes.Count-1)] -join ',') -ceq 'BootNext,GuUr4Policy') 'Last-attempt renewal route order differs'
 Assert ([Ur4R3.Protocol]::ReadBank($script:Vars.GuUr4Policy.Data).Used -eq 0) 'Healthy last attempt did not renew'
}
foreach($foreign in @($false,$true)){
 $isForeign=$foreign;New-Case ('disable-next-foreign-'+$foreign){
  Invoke-UaInstall | Out-Null;Set-EngineBoot;$value=if($isForeign){[byte[]]@(5,0)}else{[byte[]]@(0,0x73)}
  $script:Vars.BootNext=[Ur4R3.Variable]::new($true,7,$value);Invoke-UaDisable | Out-Null
  Assert ($script:Vars.ContainsKey('BootNext') -eq $isForeign) 'Recovery deleted foreign or retained owned next route'
 }
}
New-Case 'bootstrap-csharp-option-byte-identity' {
 $option=[IO.File]::ReadAllBytes((Join-Path $PSScriptRoot '../verification/bootstrap-review-final/OPTION.bin'))
 Assert ([Ur4R3.Protocol]::Same($option,[Ur4R3.Protocol]::LoadOption([guid]'00000001-0002-0003-0400-000000000000',4))) 'C/C# dispatcher option differs'
}
New-Case 'old-r2-and-new-r3-types-coexist' {
 if(-not ('Ur4R2.Protocol' -as [type])){Add-Type -Path @((Join-Path $PSScriptRoot 'fixtures/legacy-r2/Firmware.cs'),(Join-Path $PSScriptRoot 'fixtures/legacy-r2/Protocol.cs'))}
 $s=[guid]::NewGuid()
 Assert ([Ur4R3.Protocol]::Same([Ur4R3.Protocol]::NewBank($s),[Ur4R2.Protocol]::NewBank($s))) 'R3 changed live journal ABI'
 Assert ([Ur4R3.Protocol]::Same([Ur4R3.Protocol]::EngineOption($s,4),[Ur4R2.Protocol]::LoadOption($s,4))) 'Old loaded types affected engine option'
 Assert (-not [Ur4R3.Protocol]::Same([Ur4R3.Protocol]::LoadOption($s,4),[Ur4R2.Protocol]::LoadOption($s,4))) 'New types did not select dispatcher'
}
$script:RealCopyDispatcher=${function:Copy-UaDispatcher}
function Get-UaR2Prepared {[ordered]@{request=$script:R2Request;payload_root='modeled';task=[ordered]@{modeled=$true}}}
function Copy-UaDispatcher([string]$Root){$script:DispatcherCopies++;if($script:Fault -ceq 'dispatcher-copy'){throw 'modeled copy failure'}}
function Update-UaRouteWorkers($Path,$Receipt){
 $script:RouteWorkerUpdates++;if($script:Fault -ceq 'route-worker-update'){throw 'modeled worker update failure'}
 $script:ProtectedRequest=Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json
 Assert ($script:ProtectedRequest.route_revision -eq 3) 'Wrong route revision'
}
function Enable-UaExistingTask {if($script:Fault -ceq 'route-enable'){throw 'modeled enable failure'}}
foreach($name in @('Get-UaR2Prepared','Copy-UaDispatcher','Update-UaRouteWorkers','Enable-UaExistingTask')){Assert ((Get-Command $name).CommandType -eq 'Function') 'Route OS boundary missing'}
function Set-R2RouteFixture {
 Invoke-UaInstall | Out-Null
 $script:R2Request=$script:ProtectedRequest | ConvertTo-Json -Depth 20 | ConvertFrom-Json
 $script:R2Request.option_base64=[Convert]::ToBase64String([Ur4R3.Protocol]::EngineOption([guid]$script:R2Request.session,4))
 $script:Vars.Boot7300.Data=[Convert]::FromBase64String($script:R2Request.option_base64)
 $script:Vars.BootOrder.Data=[byte[]]@(0,0,2,0,0,0x73,1,0x73,2,0x73,3,0x73)
 $plan=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'ROUTE-PLAN.json') -Raw | ConvertFrom-Json
 $script:Vars.Boot0000=[Ur4R3.Variable]::new($true,7,[Convert]::FromBase64String($plan.canonical_windows_entry.base64))
 $script:BankBefore=[byte[]]$script:Vars.GuUr4Policy.Data.Clone();$script:OrderBefore=[byte[]]$script:Vars.BootOrder.Data.Clone()
 $script:Writes.Clear();$script:TaskStops=0;$script:DispatcherCopies=0;$script:RouteWorkerUpdates=0
}
New-Case 'route-fix-preserves-live-journal-engine-and-normal-order' {
 Set-R2RouteFixture;$result=Invoke-UaRouteFix
 Assert ($result.result -ceq 'PASS_UR4_R3_ROUTE_FIXED_BOOTNEXT_STAGED') 'Route fix failed'
 Assert (($script:Writes -join ',') -ceq 'Boot7300,BootNext') 'Route fix wrote journal or order'
 Assert ([Ur4R3.Protocol]::Same($script:BankBefore,$script:Vars.GuUr4Policy.Data) -and [Ur4R3.Protocol]::Same($script:OrderBefore,$script:Vars.BootOrder.Data)) 'Route fix changed budget/order'
 Assert ($script:TaskStops -eq 1 -and $script:DispatcherCopies -eq 1 -and $script:RouteWorkerUpdates -eq 1) 'Route fix skipped or repeated phases'
 Assert ($script:ProtectedRequest.session -ceq $script:R2Request.session) 'Route fix changed session'
}
foreach($fault in @('route-spent','route-guard','route-next','route-entry','route-policy','route-windows-fallback','loader-changed')){
 $chosen=$fault;New-Case ('route-fix-refuse-'+$fault){
  Set-R2RouteFixture
  switch($chosen){
   'route-spent' {$b=$script:Vars.GuUr4Policy.Data;$b[16]=1;$b[20]=1;$b[48]=9;Set-Crc $b 88}
   'route-guard' {$script:Vars.GuUr4BootGuard=[Ur4R3.Variable]::new($true,6,$script:BankBefore)}
   'route-next' {$script:Vars.BootNext=[Ur4R3.Variable]::new($true,7,[byte[]]@(5,0))}
   'route-entry' {$script:Vars.Boot7300.Data[0]=0}
   'route-policy' {$script:Vars.GuUr4Policy.Attributes=6}
   'route-windows-fallback' {$script:Vars.Boot0000.Data[0]=0}
   'loader-changed' {$script:Fault='loader-changed'}
  }
  Expect-Stop {Invoke-UaRouteFix};Assert ($script:Writes.Count -eq 0 -and $script:TaskStops -eq 0) 'Invalid state reached route mutation'
 }
}
foreach($fault in @('dispatcher-copy','route-worker-update','route-enable','entry-write','next-write')){
 $chosen=$fault;New-Case ('route-fix-partial-'+$fault){
  Set-R2RouteFixture;$script:Fault=$chosen;Expect-Stop {Invoke-UaRouteFix}
  Assert ([Ur4R3.Protocol]::Same($script:BankBefore,$script:Vars.GuUr4Policy.Data)) 'Partial failure altered live journal'
 }
}
New-Case 'route-dispatcher-copy-flush-readback-refuses-existing' {
 & $script:RealCopyDispatcher $script:CaseDir
 Assert ((Get-UaHash (Join-Path $script:CaseDir 'AUTO-BOOT.efi')) -ceq (Get-UaHash (Join-Path $script:UaKit 'payload/AUTO-BOOT.efi'))) 'Dispatcher copy differs'
 Expect-Stop {& $script:RealCopyDispatcher $script:CaseDir}
}
$report=[ordered]@{passed=$true;count=$script:Cases.Count;powershell=$PSVersionTable.PSVersion.ToString();all_os_boundaries_mocked_before_actions=$true;
 real_firmware_esp_task_registry_device_mutations=0;receipt_negative_variants=176;cases=@($script:Cases.ToArray())}
Save-UaJson (Join-Path $OutputDirectory 'RESULT.json') $report
ConvertTo-Json -InputObject ([ordered]@{passed=$true;count=$script:Cases.Count;powershell=$PSVersionTable.PSVersion.ToString()})
