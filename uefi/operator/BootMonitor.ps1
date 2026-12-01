# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$script:MonitorRoot=$PSScriptRoot
function Read-BootRequest {Get-Content -LiteralPath (Join-Path $script:MonitorRoot 'INSTALL.json') -Raw | ConvertFrom-Json}
function Initialize-BootTypes($Request){
 foreach($pin in $Request.worker_hashes){if((Get-FileHash -LiteralPath (Join-Path $script:MonitorRoot $pin.name) -Algorithm SHA256).Hash -ine $pin.sha256){throw 'Protected monitor payload hash differs.'}}
 if(-not ('Ur4R3.Protocol' -as [type])){Add-Type -Path @((Join-Path $script:MonitorRoot 'Firmware.cs'),(Join-Path $script:MonitorRoot 'Protocol.cs'))}
}
function New-BootFirmware {[Ur4R3.FirmwareSession]::new()}
function Read-BootTime {(Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime()}
function Wait-BootHealthyAge([DateTime]$Boot){while(([DateTime]::UtcNow-$Boot).TotalSeconds -lt 180){Start-Sleep -Seconds 5}}
function Get-BootHealth([DateTime]$Boot){
 $state=$null;$healthy=$false;$errorText=$null
 try{
  . (Join-Path $script:MonitorRoot 'StateReader.ps1')
  $state=Get-Ur3State;Assert-Ur3Inert $state
  $healthy=$state.gpu_status -eq 'OK' -and $state.properties.ProblemCode -eq 0 -and $state.properties.DriverInfPath -eq 'oem74.inf' -and
   -not $state.code_integrity.test_signing_effective -and $state.secure_boot.UEFISecureBootEnabled.value -eq 0 -and $null -eq $state.parameters -and
   @($state.drivers).Count -eq 0 -and @($state.unlock_tasks).Count -eq 0 -and ([DateTime]$state.boot_utc).ToUniversalTime() -eq $Boot.ToUniversalTime()
  $driver='C:\Windows\System32\DriverStore\FileRepository\nvtfsi.inf_amd64_a9f45ac1e5edde2a\nvlddmkm.sys'
  $healthy=$healthy -and (Get-FileHash -LiteralPath $driver -Algorithm SHA256).Hash -ieq 'db407b964c11441642a1642a0922c35990de974c267a08537c3432765365f84b' -and
   (Get-FileHash -LiteralPath 'C:\Windows\INF\oem74.inf' -Algorithm SHA256).Hash -ieq '4e8054d93b8b51ceb5a012d86d16df4af1bff1c7388ef68c11488eae993be419'
 }catch{$healthy=$false;$errorText=[string]$_}
 [ordered]@{healthy=$healthy;state=$state;error=$errorText}
}
function Save-Monitor([string]$Name,$Value){
 $captures=Join-Path $script:MonitorRoot 'captures';New-Item -ItemType Directory -Path $captures -Force | Out-Null
 $path=Join-Path $captures $Name;$temporary=$path+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
 $bytes=[Text.UTF8Encoding]::new($false).GetBytes((ConvertTo-Json -InputObject $Value -Depth 20)+[Environment]::NewLine)
 $file=[IO.File]::Open($temporary,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
 try{$file.Write($bytes,0,$bytes.Length);$file.Flush($true)}finally{$file.Dispose()};[IO.File]::Move($temporary,$path)
 # Read-only-to-Users copy: root/protected data remains SYSTEM/Admin only.
 # These files are status/proof data, never executable or an arming input.
 if($Name.EndsWith('-CORE.json') -or $Name.EndsWith('-ACK.json') -or $Name.EndsWith('-ERROR.json')){
  $public=Join-Path $script:MonitorRoot 'public';$target=Join-Path $public $Name;$temp=$target+'.'+[guid]::NewGuid().ToString('N')+'.tmp'
  $copy=[IO.File]::Open($temp,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
  try{$copy.Write($bytes,0,$bytes.Length);$copy.Flush($true)}finally{$copy.Dispose()};[IO.File]::Move($temp,$target)
 }
}
function Monitor-Variable($Value){[ordered]@{exists=$Value.Exists;attributes=$Value.Attributes;base64=[Convert]::ToBase64String($Value.Data)}}
function Set-BootNextRoute($Fw,$Request){
 $entry=$Fw.Read($Request.entry,[Ur4R3.Protocol]::Global)
 if(-not $entry.Exists -or $entry.Attributes -ne 7 -or -not [Ur4R3.Protocol]::SameBootOption($entry.Data,[Convert]::FromBase64String($Request.option_base64),[uint32]$Request.source_partition_number)){throw 'Dispatcher boot entry changed; no route renewal.'}
 $next=$Fw.Read('BootNext',[Ur4R3.Protocol]::Global);$wanted=[BitConverter]::GetBytes([uint16]$Request.entry_id)
 if($next.Exists -and ($next.Attributes -ne 7 -or -not [Ur4R3.Protocol]::Same($next.Data,$wanted))){throw 'Foreign BootNext preserved; no renewal.'}
 $Fw.Write('BootNext',[Ur4R3.Protocol]::Global,$wanted,7)
}
function Clear-BootNextRoute($Fw,$Request){
 $next=$Fw.Read('BootNext',[Ur4R3.Protocol]::Global)
 if($next.Exists -and $next.Attributes -eq 7 -and [Ur4R3.Protocol]::Same($next.Data,[BitConverter]::GetBytes([uint16]$Request.entry_id))){$Fw.Delete('BootNext',[Ur4R3.Protocol]::Global)}
}
function Get-BootProof($Raw,$Request,[DateTime]$Boot){
 foreach($name in @('GuUr4Policy','GuUr4BootGuard','GuUr4Receipt')){
  $wanted=if($name -ceq 'GuUr4BootGuard'){6}else{7}
  if(-not $Raw[$name].exists -or $Raw[$name].attributes -ne $wanted){throw 'Missing proof variable/attributes.'}
 }
 if(-not $Raw.BootCurrent.exists -or $Raw.BootCurrent.attributes -ne 6){throw 'BootCurrent missing.'}
 $current=[Convert]::FromBase64String($Raw.BootCurrent.base64)
 if($current.Length -ne 2 -or [BitConverter]::ToUInt16($current,0) -ne $Request.entry_id -or $Boot.ToUniversalTime() -le ([DateTime]$Request.utc).ToUniversalTime()){throw 'Not a newer enrolled EFI boot.'}
 [Ur4R3.Protocol]::ValidateProof([Convert]::FromBase64String($Raw.GuUr4Policy.base64),[Convert]::FromBase64String($Raw.GuUr4BootGuard.base64),[Convert]::FromBase64String($Raw.GuUr4Receipt.base64),[guid]$Request.session)
}
function Invoke-UaBootMonitor {
 $stamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')+'-'+[guid]::NewGuid().ToString('N');$fw=$null
 try{
  $request=Read-BootRequest;Initialize-BootTypes $request;$fw=New-BootFirmware;$raw=[ordered]@{}
  foreach($name in @('GuUr4Policy','GuUr4BootGuard','GuUr4Receipt','GuUr4RouteTrace','BootCurrent','BootOrder','BootNext')){
   $namespace=if($name.StartsWith('Boot')){[Ur4R3.Protocol]::Global}else{[Ur4R3.Protocol]::Vendor}
   $raw[$name]=Monitor-Variable ($fw.Read($name,$namespace))
  }
  Save-Monitor ($stamp+'-RAW.json') ([ordered]@{utc=[DateTime]::UtcNow.ToString('o');variables=$raw;session=$request.session})
  $boot=Read-BootTime
  $core=[ordered]@{utc=[DateTime]::UtcNow.ToString('o');boot_utc=$boot.ToString('o');session=$request.session;entry=$request.entry;
   variables=$raw;current_boot_engine_cleanup_proof=$false;mma_measured=$false}
  $proof=$null
  try{$proof=Get-BootProof $raw $request $boot;$core.current_boot_engine_cleanup_proof=$true;$core['attempt']=$proof.Attempt;$core['epoch']=$proof.Epoch;$core['used']=$proof.Bank.Used}
  catch{$core['proof_error']=[string]$_}
  # EARLY proof is flushed before waiting or driver checks. Every boot gets a
  # new file, so later login restarts cannot overwrite the earlier evidence.
  Save-Monitor ($stamp+'-CORE.json') $core
  if($null -eq $proof){return}
  Wait-BootHealthyAge $boot
  $health=Get-BootHealth $boot
  $bankBefore=[Convert]::FromBase64String($raw.GuUr4Policy.base64);$fresh=$fw.Read('GuUr4Policy',[Ur4R3.Protocol]::Vendor)
  if(-not $fresh.Exists -or $fresh.Attributes -ne 7 -or -not [Ur4R3.Protocol]::Same($fresh.Data,$bankBefore)){throw 'Policy changed before acknowledgement; no stale write.'}
  if($health.healthy){
   # Queue first. A reset before acknowledgement cannot replenish the budget;
   # a completed acknowledgement always has its next route already durable.
   Set-BootNextRoute $fw $request
   $new=[Ur4R3.Protocol]::Acknowledge($bankBefore,[uint64]$boot.ToFileTimeUtc(),$proof.Attempt);$result='PASS_HEALTHY_BOOT_RENEWED_SEVEN'
  }
  else{$new=[Ur4R3.Protocol]::Disable($bankBefore);$result='DISABLED_UNHEALTHY_WINDOWS'}
  $fw.Write('GuUr4Policy',[Ur4R3.Protocol]::Vendor,$new,7)
  if(-not $health.healthy){Clear-BootNextRoute $fw $request}
  Save-Monitor ($stamp+'-ACK.json') ([ordered]@{result=$result;utc=[DateTime]::UtcNow.ToString('o');boot_utc=$boot.ToString('o');attempt=$proof.Attempt;
   state=$health.state;policy_before=[Convert]::ToBase64String($bankBefore);policy_after=[Convert]::ToBase64String($new);boot_next_after=(Monitor-Variable ($fw.Read('BootNext',[Ur4R3.Protocol]::Global)));tensor_rate_measured=$false;health_error=$health.error})
 }catch{Save-Monitor ($stamp+'-ERROR.json') ([ordered]@{utc=[DateTime]::UtcNow.ToString('o');error=[string]$_;no_renewal_claimed=$true});throw}
 finally{if($null -ne $fw){$fw.Dispose()}}
}
if($MyInvocation.InvocationName -ne '.'){Invoke-UaBootMonitor}
