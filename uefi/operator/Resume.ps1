# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
function Get-UaPartialState {
 $oldKit=Join-Path $script:UaWorkspace 'internal-uefi-unlock-UR4'
 if((Get-UaHash (Join-Path $oldKit 'MANIFEST.json')) -cne 'a9a1ef0d5b799fc72c15f080d78d535b1d26e6b3ead14797f0159a49b55dbf6a'){throw 'Original sealed manifest differs.'}
 $requestPath=Join-Path $script:UaRuntime 'INSTALL.json'
 $request=Get-UaProtectedRequest
 if((Get-UaHash $requestPath) -cne (Get-UaHash (Join-Path $script:UaProtected 'INSTALL.json')) -or
    (Get-UaHash $requestPath) -cne (Get-UaHash (Join-Path $script:UaProtected 'public/INSTALL.json'))){throw 'Partial installation requests differ.'}
 $failure=Get-Content -LiteralPath (Join-Path $script:UaRuntime 'INSTALL-FAILURE.json') -Raw | ConvertFrom-Json
 if($failure.error -cne 'Task ACL grants unexpected rights.' -or (Test-Path -LiteralPath (Join-Path $script:UaRuntime 'INSTALL-RESULT.json'))){throw 'Not the known ACL-check partial installation.'}
 if($request.max_attempts -ne 5){throw 'Expected saved five-attempt blueprint.'}
 $oldManifest=Get-Content -LiteralPath (Join-Path $oldKit 'MANIFEST.json') -Raw | ConvertFrom-Json
 foreach($pin in $request.worker_hashes){
  $old=@($oldManifest.files | Where-Object path -CEQ ('operator/'+$pin.name))
  if($old.Count -ne 1 -or $old[0].sha256 -cne $pin.sha256){throw 'Protected source is not the original pinned worker.'}
 }
 $root='\\?\Volume{11111111-1111-4111-8111-111111111111}\EFI\GA104\UR4'
 foreach($pin in @($oldManifest.files | Where-Object {$_.path.StartsWith('payload/')})){
  $target=Join-Path $root $pin.path.Substring(8)
  $digest=[Security.Cryptography.SHA256]::Create()
  try{$actual=[BitConverter]::ToString($digest.ComputeHash([IO.File]::ReadAllBytes($target))).Replace('-','').ToLowerInvariant()}finally{$digest.Dispose()}
  if($actual -cne $pin.sha256){throw 'Existing ESP payload differs from exact five-attempt preparation.'}
 }
 $task=Get-UaTaskEvidence -AllowDisabled
 [ordered]@{request=$request;request_path=$requestPath;task=$task;original_failure=$failure;payload_root=$root}
}
function Replace-UaPreparedFile([string]$Source,[string]$Target,[string]$Backup,[bool]$Protected,[bool]$Public){
 if([IO.File]::Exists($Backup)){throw 'Resume backup already exists.'}
 [IO.File]::WriteAllBytes($Backup,[IO.File]::ReadAllBytes($Target))
 $pending=$Target+'.route3-pending'
 if([IO.File]::Exists($pending)){throw 'Pending replacement exists; inspect partial resume.'}
 if($Protected){Copy-UaProtectedFile $Source $pending $Public}else{
  $bytes=[IO.File]::ReadAllBytes($Source);$stream=[IO.File]::Open($pending,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
  try{$stream.Write($bytes,0,$bytes.Length);$stream.Flush($true)}finally{$stream.Dispose()}
 }
 # Route-fix caller has verified normal Windows first and BootNext absent,
 # and stopped the worker. The original EFI/engine stays unchanged. The NEW
 # dispatcher is referenced only after all worker bytes/ACLs are verified.
 $data=[IO.File]::ReadAllBytes($pending);$stream=[IO.File]::Open($Target,[IO.FileMode]::Truncate,[IO.FileAccess]::Write,[IO.FileShare]::None)
 try{$stream.Write($data,0,$data.Length);$stream.Flush($true)}finally{$stream.Dispose()}
 if(-not [Ur4R3.Protocol]::Same($data,[IO.File]::ReadAllBytes($Target))){throw 'Replacement readback differs.'}
}
function Update-UaPreparedFiles($Partial,[string]$NewRequest,[string]$Receipt){
 $root=$Partial.payload_root
 Replace-UaPreparedFile (Join-Path $script:UaKit 'payload/GA104-UR4.efi') (Join-Path $root 'GA104-UR4.efi') (Join-Path $Receipt 'BEFORE-GA104-UR4-FIVE.efi') $false $false
 foreach($name in @('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1')){
  Replace-UaPreparedFile (Join-Path $PSScriptRoot $name) (Join-Path $script:UaProtected $name) (Join-Path $Receipt ('BEFORE-'+$name)) $true $false
 }
 Replace-UaPreparedFile $NewRequest (Join-Path $script:UaProtected 'INSTALL.json') (Join-Path $Receipt 'BEFORE-PROTECTED-INSTALL.json') $true $false
 Replace-UaPreparedFile $NewRequest (Join-Path $script:UaProtected 'public/INSTALL.json') (Join-Path $Receipt 'BEFORE-PUBLIC-INSTALL.json') $true $true
 Assert-UaProtection
 $active=Get-UaProtectedRequest
 if($active.max_attempts -ne 7 -or $active.session -cne $Partial.request.session){throw 'Updated protected request differs.'}
 foreach($pin in $active.worker_hashes){if((Get-UaHash (Join-Path $script:UaProtected $pin.name)) -cne $pin.sha256){throw 'Updated protected bytes differ.'}}
}
function Enable-UaExistingTask {
 $before=Get-UaTaskEvidence -AllowDisabled
 Enable-ScheduledTask -TaskName $script:UaTask -ErrorAction Stop | Out-Null
 $after=Get-UaTaskEvidence
 if($after.task.State -eq 'Disabled'){throw 'Existing monitor did not enable.'}
}
function Assert-UaUnenrolled($Fw,$Request){
 $globalGuid=[Ur4R3.Protocol]::Global;$vendor=[Ur4R3.Protocol]::Vendor
 Assert-UaVariable ($Fw.Read('BootOrder',$globalGuid)) $Request.boot_order_before
 if($Fw.Read('BootNext',$globalGuid).Exists -or $Fw.Read($Request.entry,$globalGuid).Exists -or
    $Fw.Read('GuUr4Policy',$vendor).Exists -or $Fw.Read('GuUr4BootGuard',$vendor).Exists -or $Fw.Read('GuUr4Receipt',$vendor).Exists){throw 'UR4 firmware state is no longer pristine; refusing to reset/re-enroll.'}
}
function Invoke-UaResumeSeven {
 Assert-UaAdmin
 $partial=Get-UaPartialState;$identity=Get-UaIdentity;$state=Get-UaReadiness;$old=$partial.request
 $bank=[Ur4R3.Protocol]::UpgradeUnspentBlueprint([Convert]::FromBase64String($old.policy_base64),[guid]$old.session)
 $fw=New-UaFirmware;$receipt=Join-Path $script:UaRuntime ('resume-seven-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
 try{
  Assert-UaUnenrolled $fw $old
  New-Item -ItemType Directory -Path $receipt | Out-Null
  Save-UaJson (Join-Path $receipt 'BEFORE.json') ([ordered]@{partial=$partial;identity=$identity;windows=$state})
  $loader=Get-UaWindowsLoader $receipt
  if($loader.sha256 -cne $old.loader.sha256){throw 'Windows loader changed since the partial installation.'}
  Stop-UaTask
  # Copy the saved object; do not overwrite its original five-attempt history.
  $new=$old | ConvertTo-Json -Depth 20 | ConvertFrom-Json
  $new.utc=[DateTime]::UtcNow.ToString('o');$new.preboot_boot_utc=$state.boot_utc;$new.max_attempts=7;$new.loader=$loader
  $new.source_partition_number=$identity.partition.number
  $option=[Ur4R3.Protocol]::LoadOption([guid]$new.session,[uint32]$new.source_partition_number)
  $new.option_base64=[Convert]::ToBase64String($option);$new.policy_base64=[Convert]::ToBase64String($bank)
  $new.worker_hashes=@('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1') | ForEach-Object {[ordered]@{name=$_;sha256=(Get-UaHash (Join-Path $PSScriptRoot $_))}}
  $new.payload.efi_sha256=Get-UaHash (Join-Path $script:UaKit 'payload/GA104-UR4.efi')
  $requestPath=Join-Path $receipt 'INSTALL-SEVEN.json';Save-UaJson $requestPath $new
  Update-UaPreparedFiles $partial $requestPath $receipt
  Enable-UaExistingTask
  Assert-UaUnenrolled $fw $old
  $globalGuid=[Ur4R3.Protocol]::Global;$vendor=[Ur4R3.Protocol]::Vendor
  $fw.Write($new.entry,$globalGuid,$option,7)
  $fw.Write('GuUr4Policy',$vendor,$bank,7)
  Assert-UaVariable ($fw.Read('BootOrder',$globalGuid)) $old.boot_order_before
  [byte[]]$newOrder=[byte[]]([BitConverter]::GetBytes([uint16]$new.entry_id)+[Convert]::FromBase64String($old.boot_order_before.base64))
  $fw.Write('BootOrder',$globalGuid,$newOrder,7)
  $result=[ordered]@{result='PASS_UR4_RESUMED_SEVEN_ATTEMPTS';entry=$new.entry;max_attempts=7;used=0;remaining=7;session=$new.session;
   automatic_unlock_enabled=$true;task_recreated=$false;task_acl_changed=$false;assets_changed=$false;receipt=$receipt;
   active_request=(Join-Path $script:UaProtected 'INSTALL.json');next='Full Windows shutdown, then power on without USB. Let stable Windows reach three minutes, then inspect proof and MMA.'}
  Save-UaJson (Join-Path $receipt 'RESULT.json') $result
  Save-UaJson (Join-Path $script:UaRuntime 'INSTALL-RESULT.json') $result
  $result
 }catch{
  if(Test-Path -LiteralPath $receipt){Save-UaJson (Join-Path $receipt 'FAILURE.json') ([ordered]@{error=[string]$_;partial_state_possible=$true;automatic_retry=$false})}
  throw
 }finally{$fw.Dispose()}
}
