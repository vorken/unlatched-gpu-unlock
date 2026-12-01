# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
function Get-UaR2Prepared {
 Assert-UaProtection
 $old=Join-Path $script:UaWorkspace 'internal-uefi-unlock-UR4-r2'
 if((Get-UaHash (Join-Path $old 'MANIFEST.json')) -cne '5bbb6dbab3d1946b43e248b7129e20f9f1e16e6c20b70a306ec340e664db90d6'){throw 'Sealed R2 manifest differs.'}
 $request=Get-Content -LiteralPath (Join-Path $script:UaProtected 'INSTALL.json') -Raw | ConvertFrom-Json
 $plan=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'ROUTE-PLAN.json') -Raw | ConvertFrom-Json
 if($request.session -cne $plan.session -or $request.payload.efi_sha256 -cne $plan.engine_sha256){throw 'Enrollment differs from captured route plan.'}
 if((Get-UaHash (Join-Path $script:UaProtected 'INSTALL.json')) -cne (Get-UaHash (Join-Path $script:UaProtected 'public/INSTALL.json'))){throw 'R2 active requests differ.'}
 if($request.entry -cne 'Boot7300' -or $request.entry_id -ne 0x7300 -or $request.max_attempts -ne 7 -or
    -not [Ur4R3.Protocol]::Same([Convert]::FromBase64String($request.option_base64),[Ur4R3.Protocol]::EngineOption([guid]$request.session,[uint32]$request.source_partition_number))){throw 'Not the captured R2 enrollment.'}
 $manifest=Get-Content -LiteralPath (Join-Path $old 'MANIFEST.json') -Raw | ConvertFrom-Json
 if(@($request.worker_hashes).Count -ne 4 -or @($request.worker_hashes.name | Sort-Object -Unique).Count -ne 4){throw 'R2 worker coverage differs.'}
 foreach($pin in $request.worker_hashes){
  $known=@($manifest.files | Where-Object path -CEQ ('operator/'+$pin.name))
  if($known.Count -ne 1 -or $known[0].sha256 -cne $pin.sha256 -or (Get-UaHash (Join-Path $script:UaProtected $pin.name)) -cne $pin.sha256){throw 'R2 worker bytes differ.'}
 }
 $root='\\?\Volume{11111111-1111-4111-8111-111111111111}\EFI\GA104\UR4'
 $digest=[Security.Cryptography.SHA256]::Create()
 try{foreach($pin in @($manifest.files | Where-Object {$_.path.StartsWith('payload/')})){
  $data=[IO.File]::ReadAllBytes((Join-Path $root $pin.path.Substring(8)))
  if($data.Length -ne $pin.bytes -or [BitConverter]::ToString($digest.ComputeHash($data)).Replace('-','').ToLowerInvariant() -cne $pin.sha256){throw 'Installed R2 engine/assets differ.'}
 }}finally{$digest.Dispose()}
 if([IO.File]::Exists((Join-Path $root 'AUTO-BOOT.efi'))){throw 'Dispatcher already exists; inspect partial route fix.'}
 [ordered]@{request=$request;task=(Get-UaTaskEvidence -AllowDisabled);payload_root=$root}
}
function Assert-UaRouteUnspent($Fw,$Request,$Order){
 $bank=$Fw.Read('GuUr4Policy',[Ur4R3.Protocol]::Vendor)
 if(-not $bank.Exists -or $bank.Attributes -ne 7 -or -not [Ur4R3.Protocol]::Same($bank.Data,[Convert]::FromBase64String($Request.policy_base64)) -or
    -not [Ur4R3.Protocol]::Same($bank.Data,[Ur4R3.Protocol]::NewBank([guid]$Request.session))){throw 'Live journal is not the exact captured unspent bank; no reset allowed.'}
 foreach($name in @('GuUr4BootGuard','GuUr4Receipt','GuUr4RouteTrace')){if($Fw.Read($name,[Ur4R3.Protocol]::Vendor).Exists){throw 'EFI evidence changed; inspect before routing changes.'}}
 if($Fw.Read('BootNext',[Ur4R3.Protocol]::Global).Exists){throw 'Pending BootNext preserved; route fix refused.'}
 Assert-UaVariable ($Fw.Read('BootOrder',[Ur4R3.Protocol]::Global)) $Order
}
function Copy-UaDispatcher([string]$Root){
 $data=[IO.File]::ReadAllBytes((Join-Path $script:UaKit 'payload/AUTO-BOOT.efi'));$target=Join-Path $Root 'AUTO-BOOT.efi'
 $stream=[IO.File]::Open($target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
 try{$stream.Write($data,0,$data.Length);$stream.Flush($true)}finally{$stream.Dispose()}
 if(-not [Ur4R3.Protocol]::Same($data,[IO.File]::ReadAllBytes($target))){throw 'Dispatcher readback differs.'}
}
function Update-UaRouteWorkers([string]$Request,[string]$Receipt){
 foreach($name in @('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1')){
  Replace-UaPreparedFile (Join-Path $PSScriptRoot $name) (Join-Path $script:UaProtected $name) (Join-Path $Receipt ('BEFORE-'+$name)) $true $false
 }
 Replace-UaPreparedFile $Request (Join-Path $script:UaProtected 'INSTALL.json') (Join-Path $Receipt 'BEFORE-PRIVATE-INSTALL.json') $true $false
 Replace-UaPreparedFile $Request (Join-Path $script:UaProtected 'public/INSTALL.json') (Join-Path $Receipt 'BEFORE-PUBLIC-INSTALL.json') $true $true
 $active=Get-UaProtectedRequest
 if($active.route_revision -ne 3){throw 'New protected route request differs.'}
}
function Invoke-UaRouteFix {
 Assert-UaAdmin
 $prepared=Get-UaR2Prepared;$old=$prepared.request;$identity=Get-UaIdentity;$state=Get-UaReadiness
 $fw=New-UaFirmware;$receipt=Join-Path $script:UaRuntime ('routefix-r3-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
 try{
  $order=Convert-UaVariable ($fw.Read('BootOrder',[Ur4R3.Protocol]::Global))
  $plan=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'ROUTE-PLAN.json') -Raw | ConvertFrom-Json
  Assert-UaVariable ($fw.Read('Boot0000',[Ur4R3.Protocol]::Global)) $plan.canonical_windows_entry
  $current=$fw.Read('BootCurrent',[Ur4R3.Protocol]::Global)
  if(-not $current.Exists -or $current.Attributes -ne 6 -or -not [Ur4R3.Protocol]::Same($current.Data,[byte[]]@(0,0))){throw 'Not the captured ordinary Windows boot route.'}
  if(-not $order.exists -or $order.attributes -ne 7 -or [Convert]::FromBase64String($order.base64).Length -lt 2 -or [Convert]::FromBase64String($order.base64).Length%2){throw 'Invalid normal fallback order.'}
  if([BitConverter]::ToUInt16([Convert]::FromBase64String($order.base64),0) -ne 0){throw 'Captured normal Windows fallback is no longer first.'}
  Assert-UaRouteUnspent $fw $old $order
  $entry=$fw.Read($old.entry,[Ur4R3.Protocol]::Global)
  if(-not $entry.Exists -or $entry.Attributes -ne 7 -or -not [Ur4R3.Protocol]::SameBootOption($entry.Data,[Convert]::FromBase64String($old.option_base64),[uint32]$identity.partition.number)){throw 'Existing R2 boot entry differs.'}
  New-Item -ItemType Directory -Path $receipt | Out-Null
  Save-UaJson (Join-Path $receipt 'BEFORE.json') ([ordered]@{prepared=$prepared;identity=$identity;windows=$state;order=$order;entry=(Convert-UaVariable $entry)})
  $loader=Get-UaWindowsLoader $receipt;if($loader.sha256 -cne $old.loader.sha256){throw 'Original signed Windows loader changed.'}
  Stop-UaTask
  Assert-UaRouteUnspent $fw $old $order
  Copy-UaDispatcher $prepared.payload_root
  $new=$old | ConvertTo-Json -Depth 20 | ConvertFrom-Json
  $new.utc=[DateTime]::UtcNow.ToString('o');$new.preboot_boot_utc=$state.boot_utc;$new.source_partition_number=$identity.partition.number
  $new.option_base64=[Convert]::ToBase64String([Ur4R3.Protocol]::LoadOption([guid]$new.session,[uint32]$new.source_partition_number))
  $new | Add-Member -NotePropertyName route_revision -NotePropertyValue 3
  $new.payload | Add-Member -NotePropertyName bootstrap_sha256 -NotePropertyValue (Get-UaHash (Join-Path $script:UaKit 'payload/AUTO-BOOT.efi'))
  $new.worker_hashes=@('Firmware.cs','Protocol.cs','StateReader.ps1','BootMonitor.ps1') | ForEach-Object {[ordered]@{name=$_;sha256=(Get-UaHash (Join-Path $PSScriptRoot $_))}}
  $path=Join-Path $receipt 'INSTALL-ROUTE3.json';Save-UaJson $path $new
  Update-UaRouteWorkers $path $receipt
  Enable-UaExistingTask
  Assert-UaRouteUnspent $fw $old $order
  # No write to GuUr4Policy: preserve session, epoch, counters and every byte.
  $fw.Write($old.entry,[Ur4R3.Protocol]::Global,[Convert]::FromBase64String($new.option_base64),7)
  Assert-UaRouteUnspent $fw $old $order
  $fw.Write('BootNext',[Ur4R3.Protocol]::Global,[BitConverter]::GetBytes([uint16]$old.entry_id),7)
  Assert-UaVariable ($fw.Read('BootOrder',[Ur4R3.Protocol]::Global)) $order
  if(-not [Ur4R3.Protocol]::Same($fw.Read('GuUr4Policy',[Ur4R3.Protocol]::Vendor).Data,[Convert]::FromBase64String($old.policy_base64))){throw 'Journal changed during route fix.'}
  $result=[ordered]@{result='PASS_UR4_R3_ROUTE_FIXED_BOOTNEXT_STAGED';entry=$new.entry;boot_next=$new.entry_id;
   same_journal_bytes_preserved=$true;max_attempts=7;remaining=7;normal_boot_order_preserved=$true;
   original_engine_and_assets_unchanged=$true;task_recreated=$false;recovery_or_bcd_changed=$false;
   gpu_unlock_attempted=$false;receipt=$receipt;next='Full shutdown/power on normally without F7 or USB. After stable Windows>=180s, report for proof and MMA.'}
  Save-UaJson (Join-Path $receipt 'RESULT.json') $result;$result
 }catch{
  if(Test-Path -LiteralPath $receipt){Save-UaJson (Join-Path $receipt 'FAILURE.json') ([ordered]@{error=[string]$_;no_automatic_retry=$true;partial_state_possible=$true})}
  throw
 }finally{$fw.Dispose()}
}
