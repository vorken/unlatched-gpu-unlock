# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only action tests for the unlock-attempt controller. Service, PnP,
# registry, device and certificate functions are mocked; file operations stay
# inside the test directory. Nothing here touches a driver, the real registry,
# the GPU or C:\Windows.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
Import-Module Microsoft.PowerShell.Utility -ErrorAction Stop
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
$sibling=Split-Path -Parent $root
$testRoot=Join-Path $validation ('unlock-attempt-0108-operator-model-' + (Get-Date -Format 'HHmmssfff'))
New-Item -ItemType Directory -Path $testRoot -Force | Out-Null
$source=Get-Content (Join-Path $root 'windows\unlock_attempt_control.ps1') -Raw
$source=$source.Replace('$gpu = $GpuInstanceId',"`$gpu = 'PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY'")
$source=$source.Replace('exit 0',"throw 'TEST_EXIT_OK'")
$source=$source.Replace('$bundle = $PSScriptRoot','$bundle = $script:mockBundle')
$source=$source.Replace('$stream.Flush($true)',"if (`$script:mockMarkerFlushFail) { throw 'MODEL_MARKER_FLUSH_FAILURE' }; `$stream.Flush(`$true)")
$overrides=@'
function Assert-Administrator { }
function Save-BootDiagnostics([string]$Directory,[datetime]$Since) { $script:events.Add('diagnostics-read') }
function Assert-Bundle { $script:events.Add('verify'); if($script:denyBundle){throw 'DENIED_BUNDLE'} }
function Test-Path { param([string]$LiteralPath,[string]$Path,[string]$PathType)
    $p=if($LiteralPath){$LiteralPath}else{$Path}
    if($p -eq $serviceKey){return $true}
    if($p -eq $statusKeys[0]){return $script:mockFirstShape}
    if($p -eq $statusKeys[1]){return $script:mockSecondShape}
    if($p -like 'Registry::*'){return $false}
    Microsoft.PowerShell.Management\Test-Path -LiteralPath $p
}
function Set-Mode([int]$Mode) { $script:events.Add("mode=$Mode");$script:mockMode=[uint32]$Mode }
function Flush-ServiceKey { $script:events.Add('flush') }
function New-ItemProperty { param($LiteralPath,$Name,$PropertyType,$Value,[switch]$Force)
    if($LiteralPath -notlike 'Registry::*'){throw 'UNEXPECTED_PROPERTY_PATH'}
    if($PropertyType -ne 'DWord'){throw 'UNEXPECTED_PROPERTY_TYPE'}
    $script:events.Add("token=$Name");$script:mockValues[$Name]=ConvertFrom-Dword $Value
}
function Get-ItemPropertyValue { param($LiteralPath,$Name,$ErrorAction)
    if($Name -eq 'Mode'){return [int]$script:mockMode}
    if($script:mockValues.ContainsKey($Name)){return (ConvertTo-Dword $script:mockValues[$Name])}
    throw 'UNEXPECTED_REGISTRY_QUERY'
}
function Remove-ItemProperty { param($LiteralPath,$Name) $script:events.Add("clear=$Name") }
function Remove-Item { param($LiteralPath,$Path,[switch]$Recurse,[switch]$Force,$ErrorAction)
    $p=if($LiteralPath){$LiteralPath}else{$Path}
    if($p -like 'Registry::*'){$script:events.Add("drop-status:$($script:mockDropped)");$script:mockDropped++;return}
    Microsoft.PowerShell.Management\Remove-Item -LiteralPath $p -Recurse:$Recurse -Force:$Force
}
function Open-RegistryReadOnly([string]$LiteralPath) {
    $key=[pscustomobject]@{}
    $readRecords=$script:records
    if($script:mockSplitRecords){
        if($LiteralPath -eq $statusKeys[0]){$readRecords=$script:firstRecords}
        elseif($LiteralPath -eq $statusKeys[1]){$readRecords=$script:secondRecords}
    }
    $key|Add-Member NoteProperty ModelRecords $readRecords
    $key|Add-Member ScriptMethod GetValue {param($Name,$Default,$Options)
        if($Name -eq 'Mode'){return [int]$script:mockMode}
        if(-not $this.ModelRecords.ContainsKey($Name)){return $Default}
        return ,$this.ModelRecords[$Name]
    }
    $key|Add-Member ScriptMethod Dispose {}
    return $key
}
function Get-ItemProperty { param($LiteralPath,$Name,$ErrorAction);return $null }
function Get-PnpDevice { param($InstanceId);if(-not $script:mockDeviceHealthy){throw 'MODEL_DEVICE_UNAVAILABLE'};[pscustomobject]@{Status='OK';FriendlyName='model';InstanceId=$InstanceId} }
function Get-PnpDeviceProperty { param($InstanceId,$KeyName); [pscustomobject]@{Data=0} }
function Get-WindowsDriver { param([switch]$Online)
    [pscustomobject]@{OriginalFileName='gpuunlock_pnp.inf';Driver='oem900.inf'}
    if($script:withOldPackages){
        foreach($number in 145..148){[pscustomobject]@{OriginalFileName='gpuunlock_pnp.inf';Driver="oem$number.inf"}}
    }
    if($script:unknownPackage){[pscustomobject]@{OriginalFileName=$script:unknownPackage;Driver='oem999.inf'}}
}
function Invoke-Pnp([string[]]$Arguments,[string]$Log) {
    $script:events.Add(('pnp '+($Arguments -join ' ')))
    if($Arguments -contains '/install' -and $script:mockMode -ne 0){throw 'INSTALL_NOT_INERT'}
    return 0
}
function pnputil.exe { $global:LASTEXITCODE=0; "Extension Driver Names:     $script:mockSelected"; 'Stack: nvlddmkm, ACPI, pci' }
function Get-CimInstance { param($ClassName,$Filter)
    if($ClassName -eq 'Win32_SystemDriver'){return [pscustomobject]@{State=$script:mockServiceState;PathName=$script:mockImage}}
    return [pscustomobject]@{LastBootUpTime=$script:mockBootTime}
}
function Get-Command { param($Name,$ErrorAction);if($Name -eq 'python' -and $script:mockPython){return [pscustomobject]@{Source=$script:pythonPath}};return $null }
'@
$source=$source.Replace("if (`$Action -eq 'VerifyFiles') {",$overrides+"`nif (`$Action -eq 'VerifyFiles') {")

# ---- model bundle, published INFs, firmware, records
$script:mockBundle=Join-Path $testRoot 'bundle'
$firmwareSource=Join-Path $testRoot 'firmware-source'; $firmwareBad=Join-Path $testRoot 'firmware-bad'
New-Item -ItemType Directory -Path (Join-Path $script:mockBundle 'package'),(Join-Path $testRoot 'Windows\INF'),$firmwareSource,$firmwareBad -Force | Out-Null
$inf=Join-Path $script:mockBundle 'package\gpuunlock_pnp.inf'
'unlock-test-inf' | Set-Content $inf
Copy-Item $inf (Join-Path $testRoot 'Windows\INF\oem900.inf') -Force
$older=@(@('test-signed-cold-entry-20261124','oem145.inf'),@('test-signed-cold-entry-two-loads-20261124-r1','oem146.inf'),
    @('test-signed-cold-entry-093-20261126-r1','oem147.inf'),@('test-signed-cold-entry-094-20261126','oem148.inf'))
foreach($package in $older){
    $file=Join-Path $PSScriptRoot ('fixtures\'+$package[1]+'.inf')
    if(-not (Test-Path -LiteralPath $file)){throw "Earlier package INF missing for the model: $file"}
    Copy-Item -LiteralPath $file -Destination (Join-Path $testRoot ('Windows\INF\'+$package[1])) -Force
}
'unrecognized PnP package'|Set-Content (Join-Path $testRoot 'Windows\INF\oem999.inf')
$script:mockImage=Join-Path $script:mockBundle 'package\gpuunlock_pnp.sys';'model-image'|Set-Content $script:mockImage
foreach($name in @('decode_startup.py','decode_cold_entry.py','decode_unlock_attempt.py','decode_pci_handoff.py','decode_pci_teardown.py')){ Copy-Item (Join-Path $root "windows\$name") $script:mockBundle }
$names=@('gsp_ga10x.bin','booter_load_ga102.bin','v67-ga102-610.43.03.bin','gsp_boot_ga102.bin','gsp_boot_desc_ga102.bin')
$entries=@(foreach($name in $names){
    $file=Join-Path $firmwareSource $name;('model firmware '+$name)|Set-Content $file -NoNewline
    [ordered]@{name=$name;bytes=(Get-Item $file).Length;sha256=(Get-FileHash $file -Algorithm SHA256).Hash.ToLowerInvariant()}
})
$entries|ConvertTo-Json -Depth 4|Set-Content (Join-Path $script:mockBundle 'firmware-manifest.json') -Encoding utf8
Copy-Item "$firmwareSource\*" $firmwareBad -Force
'corrupt'|Set-Content (Join-Path $firmwareBad 'gsp_ga10x.bin')
Copy-Item -LiteralPath (Join-Path $root 'windows\boot_policy.ps1') -Destination (Join-Path $script:mockBundle 'BootPolicy.ps1')
Copy-Item -LiteralPath (Join-Path $root 'windows\boot_retry.ps1') -Destination (Join-Path $script:mockBundle 'BootRetry.ps1')
$files=@(foreach($relative in @('package\gpuunlock_pnp.inf','package\gpuunlock_pnp.sys','firmware-manifest.json','BootPolicy.ps1','BootRetry.ps1')){
    [ordered]@{name=$relative;sha256=(Get-FileHash (Join-Path $script:mockBundle $relative) -Algorithm SHA256).Hash.ToLowerInvariant()}
})
[ordered]@{persistent_arming_revision=5;boot_policy_schema=2;mode=4;driver_version='0.10.8.0';attempts_per_load=1;arm_freshness_seconds=300
    hive_flush_policy='none in a load that read Mode=4 except the token itself'
    token_durability='registry flush or write-through marker; the engine refuses without one unless the arm accepts it'
    configuration_writes='cold span Command word plus guarded same-attempt MSI replay after completed reset';files=$files}|ConvertTo-Json -Depth 5|
    Set-Content (Join-Path $script:mockBundle 'unsigned-manifest.json') -Encoding utf8
$script:records=[Collections.Generic.Dictionary[string,object]]::new()
$recordPath=Join-Path $validation 'host\unlock-capabilities.bin'
$coldPath=Join-Path $validation 'host\cold-ready.bin'
if(-not (Test-Path $recordPath)){throw "Native record fixture missing: $recordPath"}
$script:records['UnlockRecord']=[IO.File]::ReadAllBytes($recordPath)
$script:records['ColdRecord']=[IO.File]::ReadAllBytes($coldPath)
$script:completeLog=('log-start '+('x'*5000)+' WDF common buffer attempted=1 status=0xc000000d bytes=61440 log-end')
$script:records['Log']=[Text.Encoding]::UTF8.GetBytes($script:completeLog+[char]0)
$corrupt=[IO.File]::ReadAllBytes($recordPath);$corrupt[0]=0
$script:corruptRecord=$corrupt
$script:goodRecord=$script:records['UnlockRecord']

# ---- model state
$script:mockMarkerFlushFail=$false
$script:mockSplitRecords=$false
$script:mockMode=0;$script:denyBundle=$false;$script:mockDropped=0
$script:mockPython=$true;$script:mockFirstShape=$false;$script:mockSecondShape=$false
$script:mockBootTime=[datetime]'2026-11-26T20:00:00Z'
$script:pythonPath=(Get-Command python).Source
$script:mockSelected='oem900.inf';$script:mockServiceState='Stopped'
$script:withOldPackages=$true;$script:unknownPackage=''
$script:mockDeviceHealthy=$true
$script:mockValues=[Collections.Generic.Dictionary[string,uint32]]::new()
$script:events=[Collections.Generic.List[string]]::new()
$run=Join-Path $testRoot 'run';New-Item -ItemType Directory -Path $run -Force | Out-Null
$scriptblock=[scriptblock]::Create($source)
function Invoke-Model([string]$Action,[string]$Expected='TEST_EXIT_OK',[string]$Firmware='',[switch]$Accept) {
    $script:events.Clear();$caught=''
    try { & $scriptblock -Action $Action -RunDirectory $run -FirmwareSource $Firmware -AcceptReplayRisk:$Accept -BootProvenance AttemptBoot -DisplayStatus Normal } catch {$caught=$_.Exception.Message}
    $matched=if($Expected.EndsWith('*')){$caught.StartsWith($Expected.TrimEnd('*'))}else{$caught -eq $Expected}
    if(-not $matched){throw "$Action returned [$caught], expected [$Expected]"}
}
function Require([bool]$Condition,[string]$Why) {if(-not $Condition){throw $Why}}
function Last-Collection { Get-ChildItem -LiteralPath $run -Directory -Filter 'collect-*'|Sort-Object Name|Select-Object -Last 1 }
$target=Join-Path $testRoot 'Windows\System32\drivers\gpuunlock\610.43.03'
$oldWindir=$env:windir;$env:windir=Join-Path $testRoot 'Windows'
try {
    Invoke-Model VerifyFiles
    Require (($script:events -join ',') -eq '') 'VerifyFiles caused side effects'
    Write-Host 'PASS: VerifyFiles checks the unsigned package against its recorded hashes and has no side effects'
    'changed'|Add-Content (Join-Path $script:mockBundle 'package\gpuunlock_pnp.sys')
    Invoke-Model VerifyFiles 'Package file changed or missing: package\gpuunlock_pnp.sys'
    'model-image'|Set-Content $script:mockImage
    Write-Host 'PASS: a changed package file stops VerifyFiles'
    $manifest=Get-Content (Join-Path $script:mockBundle 'unsigned-manifest.json') -Raw|ConvertFrom-Json
    $manifest.attempts_per_load=2;$manifest|ConvertTo-Json -Depth 5|Set-Content (Join-Path $script:mockBundle 'unsigned-manifest.json') -Encoding utf8
    Invoke-Model VerifyFiles 'Unexpected unlock-attempt package manifest'
    $manifest.attempts_per_load=1;$manifest|ConvertTo-Json -Depth 5|Set-Content (Join-Path $script:mockBundle 'unsigned-manifest.json') -Encoding utf8
    Write-Host 'PASS: a manifest that is not one attempt per load is refused'
    Invoke-Model Verify
    Require (($script:events -join ',') -eq 'verify') 'Verify caused side effects'
    Write-Host 'PASS: Verify has no stage, firmware, install or arm side effects'
    Invoke-Model StageFirmware 'Pass -FirmwareSource <directory holding the five pinned 610.43.03 files>'
    Require (-not (Test-Path -LiteralPath $target)) 'Missing source created the firmware target'
    Write-Host 'PASS: StageFirmware without a source writes nothing'
    Invoke-Model StageFirmware 'Firmware file has the wrong size: gsp_ga10x.bin' $firmwareBad
    Require (-not (Test-Path -LiteralPath $target)) 'A bad source created the firmware target'
    Write-Host 'PASS: a firmware source that differs from the pins is refused before anything is copied'
    'model firmware gsp_ga10x.bim'|Set-Content (Join-Path $firmwareBad 'gsp_ga10x.bin') -NoNewline	# same length, one byte changed
    Invoke-Model StageFirmware 'Firmware file does not match the pinned SHA-256: gsp_ga10x.bin' $firmwareBad
    Require (-not (Test-Path -LiteralPath $target)) 'A same-size bad source created the firmware target'
    Write-Host 'PASS: a firmware file of the right size but wrong content is refused as well'
    Invoke-Model StageFirmware 'TEST_EXIT_OK' $firmwareSource
    Require (($script:events -join ',') -notmatch 'mode=|pnp ') 'StageFirmware touched the mode or a device'
    Require (@(Get-ChildItem -LiteralPath $target -File).Count -eq 5) 'Expected exactly five staged files'
    Require ((Test-Path (Join-Path $run 'firmware-staged.json')) -and ((Get-FileHash (Join-Path $target 'gsp_ga10x.bin') -Algorithm SHA256).Hash.ToLowerInvariant() -eq $entries[0].sha256)) 'Staged firmware evidence or content wrong'
    Write-Host 'PASS: StageFirmware copies exactly the five pinned files, verifies them and records what it staged'
    Invoke-Model Stage
    Require (($script:events -join ',') -notmatch 'mode=|/install') 'Stage changed mode or installed'
    Require ((Get-Content (Join-Path $run 'published-inf.txt') -Raw).Trim() -eq 'oem900.inf') 'Missing exact recovery INF'
    Require ((Get-Content (Join-Path $run 'RECOVERY-COMMANDS.txt') -Raw) -match '/v Mode /t REG_DWORD /d 0') 'Recovery text lacks the disarm command'
    Write-Host 'PASS: Stage stages only and saves the exact recovery identity and commands'
    Write-Host 'PASS: earlier 0.9.1 to 0.9.4 cold packages are retained and accepted'
    $script:unknownPackage='gpuunlock_pnp.inf'
    Invoke-Model Stage 'Conflicting experimental package oem999.inf (gpuunlock_pnp.inf). Stop; do not remove or reinstall it automatically.'
    Require (($script:events -join ',') -notmatch 'pnp ') 'Unknown package was staged or removed'
    Write-Host 'PASS: unrecognized PnP package blocks staging without automatic cleanup'
    $script:unknownPackage='gpuunlock_reset_probe.inf'
    Invoke-Model Stage 'Conflicting experimental package oem999.inf (gpuunlock_reset_probe.inf). Stop; do not remove or reinstall it automatically.'
    Require (($script:events -join ',') -notmatch 'pnp ') 'Reset package was staged or removed'
    Write-Host 'PASS: the failed reset package blocks staging without automatic cleanup'
    $script:unknownPackage=''
    $script:mockMode=4;Invoke-Model InstallInert
    Require (($script:events -join ',') -match 'mode=0,pnp .* /install') 'InstallInert did not disarm before installation'
    Require ((Test-Path (Join-Path $run 'inert-install.json'))) 'Missing inert installation record'
    Write-Host 'PASS: InstallInert disarms before any install request and records the installation'
    $script:mockMode=0;$script:mockSelected='oem901.inf'
    Invoke-Model Arm 'Exact unlock INF is not the selected extension'
    Require (($script:events -join ',') -notmatch 'token=|mode=') 'Wrong selected extension wrote the attempt token'
    Write-Host 'PASS: wrong selected extension is rejected before any token is written'
    $script:mockSelected='oem900.inf';$script:mockServiceState='Start Pending'
    Invoke-Model Arm 'Service is absent or transitioning; stop before arming'
    Require (($script:events -join ',') -notmatch 'token=|mode=') 'Transitioning service wrote the attempt token'
    Write-Host 'PASS: transitioning service is rejected before any token is written'
    $script:mockServiceState='Stopped'
    'other-image'|Set-Content (Join-Path $testRoot 'other.sys');$script:mockImage=Join-Path $testRoot 'other.sys'
    Invoke-Model Arm 'Installed service image does not match the signed unlock image'
    Require (($script:events -join ',') -notmatch 'token=|mode=') 'Wrong image wrote the attempt token'
    Write-Host 'PASS: an installed image that is not the package image is rejected before any token is written'
    $script:mockImage=Join-Path $script:mockBundle 'package\gpuunlock_pnp.sys'
    'corrupt'|Set-Content (Join-Path $target 'v67-ga102-610.43.03.bin')
    Invoke-Model Arm 'Firmware file has the wrong size: v67-ga102-610.43.03.bin'
    Require (($script:events -join ',') -notmatch 'token=|mode=') 'Corrupt staged firmware allowed arming'
    Write-Host 'PASS: staged firmware that no longer matches the pins blocks arming'
    Copy-Item (Join-Path $firmwareSource 'v67-ga102-610.43.03.bin') (Join-Path $target 'v67-ga102-610.43.03.bin') -Force
    Microsoft.PowerShell.Management\Remove-Item -LiteralPath $target -Recurse -Force
    Invoke-Model Arm 'Firmware file missing in*'
    Require (($script:events -join ',') -notmatch 'token=|mode=') 'Missing firmware allowed arming'
    Write-Host 'PASS: unstaged firmware blocks arming'
    Invoke-Model StageFirmware 'TEST_EXIT_OK' $firmwareSource
    $script:mockMode=4
    Invoke-Model Arm 'Expected inert Mode=0'
    Require (($script:events -join ',') -notmatch 'token=') 'A non-inert mode was armed over'
    Write-Host 'PASS: arming requires the inert Mode=0'
    # A marker left by an earlier attempt is kept, then rewritten as a prepared slot.
    $marker=Join-Path $testRoot 'Windows\System32\drivers\gpuunlock\UnlockAttempt.consumed'
    'gpuunlock consumed 0000000000000000 0000000000000000'+[char]0 | Set-Content -LiteralPath $marker -Encoding ASCII -NoNewline
    $script:mockMode=0;$script:mockFirstShape=$true;$script:mockSecondShape=$true
    Invoke-Model Arm
    Require ((Test-Path (Join-Path $run 'before-arm\UnlockAttempt.consumed.txt')) -and (Get-Item -LiteralPath $marker).Length -eq 64) 'A stale marker was not kept and replaced by a fixed-size slot'
    Write-Host 'PASS: Arm keeps the stale marker and durably prepares a 64-byte slot in its place'
    Require (($script:events -join ',') -match 'token=AttemptPolicy,token=AttemptLo,token=AttemptHi,token=ArmLo,token=ArmHi,flush,mode=4$') 'Policy, identity and arming time were not made durable before Mode=4'
    Require (($script:events -join ',') -match 'drop-status:0,drop-status:1') 'Stale status keys of both shapes were not cleared'
    Require (($script:events -join ',') -notmatch 'pnp ') 'Arm restarted a device'
    $arm=Get-Content (Join-Path $run 'armed.json') -Raw|ConvertFrom-Json
    $prepared=[IO.File]::ReadAllBytes($marker)
    $expected='gpuunlock prepared '+$arm.attempt_id+('{0:x8}{1:x8}' -f $script:mockValues['ArmHi'],$script:mockValues['ArmLo'])
    Require ([Text.Encoding]::ASCII.GetString($prepared,0,51) -eq $expected -and $prepared[51] -eq 0 -and @($prepared[52..63]|Where-Object {$_ -ne 0}).Count -eq 0) 'Prepared marker does not match this arm'
    Require ($arm.marker_prepared.flushed_to_disk -and $arm.marker_prepared.bytes -eq 64 -and ($script:events -join ',') -match '^verify,mode=0,') 'Marker was not prepared from committed inert mode'
    $lo=$script:mockValues['AttemptLo'];$hi=$script:mockValues['AttemptHi']
    Require ($arm.attempt_id -eq ('{0:x8}{1:x8}' -f $hi,$lo) -and $arm.attempts -eq 1 -and $arm.arm_freshness_seconds -eq 300) 'Armed record does not describe the token'
    Require ($arm.policy -eq 0 -and -not $arm.accept_replay_risk -and $script:mockValues['AttemptPolicy'] -eq 0) 'Arming without the switch is not the cautious policy'
    Require (($arm.armed_filetime -band 4294967295L) -eq $script:mockValues['ArmLo'] -and (($arm.armed_filetime -shr 32) -band 4294967295L) -eq $script:mockValues['ArmHi']) 'Arming time in the record differs from the token'
    Require ((($lo -bor $hi) -ne 0) -and $arm.armed_filetime -gt 0) 'Invalid attempt identity or arming time'
    Write-Host 'PASS: Arm writes policy, identity and arming time, flushes, then Mode=4; clears both stale status shapes; never restarts a device'
    # The override is the operator's explicit, recorded choice.
    $runAccept=Join-Path $testRoot 'run-accept';New-Item -ItemType Directory -Path $runAccept -Force | Out-Null
    '{}' | Set-Content (Join-Path $runAccept 'inert-install.json')
    Copy-Item (Join-Path $run 'published-inf.txt') $runAccept -Force
    $script:mockMode=0;$script:events.Clear();$caught=''
    try { & $scriptblock -Action Arm -RunDirectory $runAccept -AcceptReplayRisk } catch {$caught=$_.Exception.Message}
    Require ($caught -eq 'TEST_EXIT_OK' -and $script:mockValues['AttemptPolicy'] -eq 1) "Arm with -AcceptReplayRisk returned [$caught]"
    $armAccept=Get-Content (Join-Path $runAccept 'armed.json') -Raw|ConvertFrom-Json
    Require ($armAccept.policy -eq 1 -and $armAccept.accept_replay_risk -and $armAccept.attempt_id -ne $arm.attempt_id) 'The accepted replay risk is not recorded'
    Write-Host 'PASS: -AcceptReplayRisk records policy 1 durably and in the armed record'
    Invoke-Model Arm 'This run was already armed. Do not repeat it; collect, disarm or remove, and review.'
    Require (($script:events -join ',') -notmatch 'mode=|token=') 'Repeat Arm mutated the token'
    Write-Host 'PASS: repeated arming is rejected'
    # A real file-open failure and an injected disk-flush failure both leave
    # Mode=0, with no armed.json and no Mode=4 transition.
    $originalRun=$run
    foreach($failure in @('readonly','flush')) {
        $run=Join-Path $testRoot ('run-marker-failure-'+$failure);New-Item -ItemType Directory -Path $run -Force | Out-Null
        '{}'|Set-Content (Join-Path $run 'inert-install.json');Copy-Item (Join-Path $originalRun 'published-inf.txt') $run -Force
        $script:mockMode=0;$script:mockMarkerFlushFail=$failure -eq 'flush'
        if($failure -eq 'readonly'){[IO.File]::SetAttributes($marker,[IO.FileAttributes]::ReadOnly)}
        try { Invoke-Model Arm 'Marker preparation failed; Mode stays 0:*' }
        finally {[IO.File]::SetAttributes($marker,[IO.FileAttributes]::Normal);$script:mockMarkerFlushFail=$false}
        Require ($script:mockMode -eq 0 -and ($script:events -join ',') -notmatch 'mode=4' -and -not (Test-Path (Join-Path $run 'armed.json'))) 'Marker preparation failure left an armed attempt'
        Write-Host "PASS: marker $failure failure refuses arming and preserves inert mode"
    }
    $run=$originalRun
    $script:mockMode=4
    Invoke-Model Disarm
    Require ($script:mockMode -eq 0) 'Disarm failed'
    Write-Host 'PASS: Disarm writes only the inert mode'
    $script:mockMode=0;$script:mockBootTime=[datetime]'2026-11-26T21:00:00Z'	# the restart happened
    $armPath=Join-Path $run 'armed.json';$arm=Get-Content $armPath -Raw|ConvertFrom-Json
    $arm.attempt_id='8642ace013572468'	# the identity of the native record fixture
    $arm|ConvertTo-Json|Set-Content $armPath -Encoding utf8
    Invoke-Model Collect ''
    Require (($script:events -join ',') -notmatch 'mode=|token=|/install|pnp .* /add|pnp .* /delete') 'Collect rearmed, installed or removed'
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.attempt_record_shape -eq 'Device Parameters' -and $col.attempt.stage -eq 'observed' -and $col.attempt.attempt_id -eq '8642ace013572468') 'Attempt record was not read and decoded'
    Require ($col.attempt.matches_arm -and -not $col.mode_still_armed) 'Record was not associated with the arm'
    Require ($col.attempt.mode_written -and $col.attempt.token_durable -and $col.attempt.policy -eq 'require_durable' -and $col.attempt.refusal -eq 'none') 'The token durability is misreported'
    Require ($col.attempt.engine_errno -eq 0 -and $col.attempt.final_differences -eq 14 -and $col.attempt.capability_differences -eq 14 -and $col.attempt.header_differences -eq 0) 'Attempt summary is incomplete'
    Require ($col.attempt.configuration_unchanged -eq $false -and $col.marker_present -and -not $col.marker_matches_arm) 'The configuration or the prepared marker is misreported'
    Require ($col.operator_boot_provenance -eq 'AttemptBoot') 'Boot provenance missing'
    Require ($col.automated_verdict -like 'Requires review*' -and $col.latest_cold_record_admission_ready) 'Collection fabricated a verdict or lost the cold record'
    Require ($col.service_image.matches_bundle -and $col.different_boot_since_arm) 'Current image or boot provenance missing'
    Write-Host 'PASS: Collect is read-only, decodes the attempt record from Device Parameters and makes no success claim'
    Require ((Get-Content -LiteralPath (Join-Path $last.FullName 'engine-log.txt') -Raw) -ceq $script:completeLog) 'Full engine log was truncated or changed'
    Require ([Convert]::ToBase64String([IO.File]::ReadAllBytes((Join-Path $last.FullName 'Log.bin'))) -eq [Convert]::ToBase64String($script:records['Log'])) 'Raw engine log changed'
    Write-Host 'PASS: Collect exports the entire persisted engine log as exact raw bytes and readable text'
    # GPHF must belong to both the chosen GULK identity and its final image.
    $savedUnlock=$script:records['UnlockRecord']
    $msiFixture=Join-Path $validation 'host'
    $script:records['UnlockRecord']=[IO.File]::ReadAllBytes((Join-Path $msiFixture 'unlock-msi-restored.bin'))
    $goodHandoff=[IO.File]::ReadAllBytes((Join-Path $msiFixture 'handoff-restored.bin'))
    $script:records['PciHandoffRecord']=$goodHandoff
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_handoff_decode_status -eq 'decoded' -and $col.pci_handoff.matches_attempt_record -and
        $col.pci_handoff.msi_handoff_verified_in_record -and $col.pci_handoff.writes -eq 2 -and
        -not $col.pci_handoff.nvidia_start_verified -and -not $col.pci_handoff.rate_cap_removed_verified) 'MSI evidence lost, unpaired or promoted to NVIDIA/performance proof'
    Require (Test-Path -LiteralPath (Join-Path $last.FullName 'PciHandoffRecord.bin')) 'Raw PCI handoff record was lost'
    Write-Host 'PASS: Collect pairs native GPHF images and MSI replay with GULK while keeping NVIDIA/performance unverified'
    $goodTeardown=[IO.File]::ReadAllBytes((Join-Path $msiFixture 'teardown-present.bin'))
    $script:records['PciTeardownRecord']=$goodTeardown
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown_decode_status -eq 'decoded' -and $col.pci_teardown.matches_attempt_record -and
        $col.pci_teardown.image_available -and $col.pci_teardown.msi_address_data_match_handoff -eq $false -and
        $col.pci_teardown.msi_enable_at_release -eq 0 -and $col.pci_teardown.msi_enable_at_handoff -eq 1 -and
        -not $col.pci_teardown.failure_cause_proven -and -not $col.pci_teardown.nvidia_start_verified) 'Teardown was lost, unpaired or treated as failure-cause proof'
    Write-Host 'PASS: Collect pairs the release diagnostic and shows later MSI changes without claiming their cause'
    $enableOnly=[byte[]]$goodTeardown.Clone()
    [Buffer]::BlockCopy([BitConverter]::GetBytes([Convert]::ToUInt32('fee00004',16)),0,$enableOnly,128+0x6c,4)
    $script:records['PciTeardownRecord']=$enableOnly
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown.msi_enable_at_release -eq 0 -and $col.pci_teardown.msi_enable_expected_at_release -eq 0 -and
        $col.pci_teardown.msi_enable_at_handoff -eq 1 -and $col.pci_teardown.msi_address_data_match_handoff -eq $true -and
        $col.pci_teardown.PSObject.Properties.Name -notcontains 'msi_changed_since_handoff') 'Expected MSI disabling was conflated with routing loss'
    Write-Host 'PASS: release Enable=0 is reported separately and matching address/data are preserved despite control-word change'
    $dataChanged=[byte[]]$enableOnly.Clone()
    [Buffer]::BlockCopy([BitConverter]::GetBytes([uint16]0x6a),0,$dataChanged,128+0x74,2)
    $script:records['PciTeardownRecord']=$dataChanged
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown.msi_enable_at_release -eq 0 -and $col.pci_teardown.msi_address_data_match_handoff -eq $false) 'Changed message data was hidden by expected MSI disabling'
    Write-Host 'PASS: release address/data comparison detects changed message data independently of MSI Enable'
    $wrongTeardown=[byte[]]$goodTeardown.Clone();$wrongTeardown[12]=$wrongTeardown[12] -bxor 1
    $script:records['PciTeardownRecord']=$wrongTeardown
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown_decode_status -eq 'mismatched' -and -not $col.pci_teardown.matches_attempt_record -and
        $null -eq $col.pci_teardown.msi_address_data_match_handoff) 'Different-attempt teardown accepted'
    Write-Host 'PASS: Collect refuses a release diagnostic from another attempt'
    $script:records['PciTeardownRecord']=[IO.File]::ReadAllBytes((Join-Path $msiFixture 'teardown-unavailable.bin'))
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown_decode_status -eq 'decoded' -and -not $col.pci_teardown.image_available -and
        $col.pci_teardown.unavailable_reason -eq 'inexact_read' -and $null -eq $col.pci_teardown.msi -and
        $null -eq $col.pci_teardown.msi_enable_at_release -and $null -eq $col.pci_teardown.msi_address_data_match_handoff) 'Unavailable teardown was misreported as an image'
    Write-Host 'PASS: Collect preserves unavailable release reads as unavailable diagnostic evidence'
    $script:mockSplitRecords=$true;$savedSecondShape=$script:mockSecondShape;$script:mockSecondShape=$true
    $script:firstRecords=[Collections.Generic.Dictionary[string,object]]::new();$script:secondRecords=[Collections.Generic.Dictionary[string,object]]::new()
    $script:firstRecords['UnlockRecord']=$script:records['UnlockRecord'];$script:firstRecords['PciHandoffRecord']=$goodHandoff
    $script:secondRecords['PciTeardownRecord']=$goodTeardown
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown_decode_status -eq 'absent' -and $null -eq $col.pci_teardown) 'Teardown borrowed from another registry scope'
    $script:mockSplitRecords=$false;$script:mockSecondShape=$savedSecondShape
    $script:records['PciTeardownRecord']=[byte[]]@(1,2,3)
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_teardown_decode_status -eq 'failed' -and $null -eq $col.pci_teardown -and
        (Test-Path -LiteralPath (Join-Path $last.FullName 'PciTeardownRecord.bin'))) 'Corrupt teardown was accepted or discarded'
    $script:records.Remove('PciTeardownRecord')|Out-Null
    Write-Host 'PASS: Collect rejects unrelated or corrupt release diagnostics while preserving their raw data'
    $wrongHandoff=[byte[]]$goodHandoff.Clone();$wrongHandoff[16]=$wrongHandoff[16] -bxor 1
    $script:records['PciHandoffRecord']=$wrongHandoff
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_handoff_decode_status -eq 'mismatched' -and -not $col.pci_handoff.msi_handoff_verified_in_record) 'Stale handoff identity accepted'
    Write-Host 'PASS: Collect refuses a PCI handoff record from a different attempt'
    $script:records['PciHandoffRecord']=$goodHandoff;$script:records['UnlockRecord']=$savedUnlock
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_handoff_decode_status -eq 'mismatched' -and -not $col.pci_handoff.msi_handoff_verified_in_record) 'Different final images accepted despite equal attempt ID'
    Write-Host 'PASS: Collect refuses contradictory final images even when attempt identity matches'
    $script:records['UnlockRecord']=[IO.File]::ReadAllBytes((Join-Path $msiFixture 'unlock-msi-restored.bin'))
    $script:mockSplitRecords=$true;$savedSecondShape=$script:mockSecondShape;$script:mockSecondShape=$true
    $script:firstRecords=[Collections.Generic.Dictionary[string,object]]::new()
    $script:secondRecords=[Collections.Generic.Dictionary[string,object]]::new()
    $script:firstRecords['UnlockRecord']=$script:records['UnlockRecord'];$script:secondRecords['PciHandoffRecord']=$goodHandoff
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_handoff_decode_status -eq 'absent' -and $null -eq $col.pci_handoff) 'PCI handoff borrowed from another device-key shape'
    $script:mockSplitRecords=$false;$script:mockSecondShape=$savedSecondShape
    Write-Host 'PASS: Collect never borrows PCI handoff diagnostics from the other device scope'
    $script:records['PciHandoffRecord']=[byte[]]@(1,2,3)
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.pci_handoff_decode_status -eq 'failed' -and $null -eq $col.pci_handoff -and
        (Test-Path -LiteralPath (Join-Path $last.FullName 'PciHandoffRecord.bin'))) 'Corrupt handoff was accepted or raw evidence lost'
    Write-Host 'PASS: Collect preserves corrupt raw PCI handoff data without a decoded success claim'
    $script:records.Remove('PciHandoffRecord')|Out-Null;$script:records['UnlockRecord']=$savedUnlock
    # The driver's requests for DMA memory are listed from the full engine log.
    $script:records['Log']=[Text.Encoding]::UTF8.GetBytes("log-start`r`ncommon buffer: packet32 any address answered 0x0000000012000000 for 61440 bytes after 2 request(s)`r`ncommon buffer requests: DMA enablers packet32=0x00000000 scatter32=0x00000000 default=0x00000000, tries=2`r`n  default any address: refused 0xc000009a`r`n  packet32 any address: answered 0x0000000012000000, used`r`ncommon buffer trace: allocations=10 requests=12 scope=bounded_tail; earlier lines may be absent`r`nother line`r`nlog-end"+[char]0)
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require (@($col.common_buffer_requests).Count -eq 5 -and $col.common_buffer_requests[0] -like 'common buffer: packet32 any address answered*' -and
        $col.common_buffer_requests[3] -like '*answered 0x0000000012000000, used') 'The DMA memory requests of the driver were not collected from the engine log'
    Require ($col.common_buffer_requests_scope -eq 'bounded_engine_log_tail' -and -not $col.common_buffer_history_complete -and
        $col.common_buffer_trace_totals.allocations -eq 10 -and $col.common_buffer_trace_totals.requests -eq 12) 'Trace completeness or totals misreported'
    Write-Host 'PASS: Collect lists retained DMA request lines and totals with explicit bounded-tail scope'
    $requestLog=$script:records['Log']
    $script:mockSplitRecords=$true;$script:mockFirstShape=$true;$script:mockSecondShape=$true
    $script:firstRecords=[Collections.Generic.Dictionary[string,object]]::new()
    $script:secondRecords=[Collections.Generic.Dictionary[string,object]]::new()
    $script:firstRecords['UnlockRecord']=$script:goodRecord
    $script:firstRecords['Log']=[Text.Encoding]::UTF8.GetBytes('primary log without DMA requests')
    $script:secondRecords['UnlockRecord']=$script:goodRecord
    $script:secondRecords['Log']=$requestLog
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.attempt_record_shape -eq 'Device Parameters' -and $null -eq $col.common_buffer_requests -and
        $col.common_buffer_log_shape -eq 'Device Parameters' -and $null -eq $col.common_buffer_trace_totals) 'Borrowed unrelated secondary diagnostics'
    Write-Host 'PASS: primary unlock record never borrows DMA diagnostics from an unrelated secondary scope'
    $script:firstRecords.Remove('UnlockRecord')|Out-Null
    $script:firstRecords['Log']=[Text.Encoding]::UTF8.GetBytes('common buffer: STALE_PRIMARY answered 0xdead0000')
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.attempt_record_shape -eq 'doubled Device Parameters' -and $col.common_buffer_log_shape -eq 'doubled Device Parameters' -and
        ($col.common_buffer_requests -join ' ') -notmatch 'STALE_PRIMARY' -and $col.common_buffer_trace_totals.requests -eq 12) 'Wrong scope paired with secondary unlock record'
    Write-Host 'PASS: secondary unlock record uses only its own DMA diagnostics despite a stale primary log'
    $script:mockSplitRecords=$false
    $script:records['Log']=[Text.Encoding]::UTF8.GetBytes($script:completeLog+[char]0)
    $script:mockFirstShape=$false;$script:mockSecondShape=$true
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.attempt_record_shape -eq 'doubled Device Parameters' -and $col.attempt.stage -eq 'observed' -and (Test-Path (Join-Path $last.FullName 'second-shape\UnlockRecord.bin'))) 'Record under the doubled path was not found'
    Write-Host 'PASS: Collect finds the record under the doubled Device Parameters path as well'
    Require ((Get-Content -LiteralPath (Join-Path $last.FullName 'second-shape\engine-log.txt') -Raw) -ceq $script:completeLog) 'Doubled-shape log missing or truncated'
    $savedCold=$script:records['ColdRecord']
    $script:records['ColdRecord']=[IO.File]::ReadAllBytes((Join-Path $root 'windows\tests\dma_lifecycle\fixtures\cold-engine-0104.bin'))
    $script:records['UnlockRecord']=[IO.File]::ReadAllBytes((Join-Path $root 'windows\tests\dma_lifecycle\fixtures\unlock-allocation-failed-0104.bin'))
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.cold_record_decode_status -eq 'decoded' -and $col.latest_cold_record.scope -eq 'engine_hook' -and $col.latest_cold_record.entry_ready -and $col.latest_cold_record.engine_hook_called) 'Hardware cold record not decoded as engine hook'
    Require (-not $col.latest_cold_record_admission_ready -and -not $col.latest_cold_record.admission_only_ready -and $col.attempt.engine_errno -eq -12 -and -not $col.attempt.engine_reported_success) 'Engine hook fabricated admission-only or unlock success'
    Write-Host 'PASS: Collect decodes real hardware engine-hook evidence without fabricating admission-only or engine success'
    $badCold=[byte[]]$script:records['ColdRecord'].Clone();$badCold[0]=0;$script:records['ColdRecord']=$badCold
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.cold_record_decode_status -eq 'failed' -and $null -eq $col.latest_cold_record -and -not $col.latest_cold_record_admission_ready) 'Corrupt cold record fabricated evidence'
    Require (Test-Path -LiteralPath (Join-Path $last.FullName 'second-shape\ColdRecord.bin')) 'Corrupt cold record lost'
    Write-Host 'PASS: failed cold decoding preserves the raw evidence and explicitly reports failure'
    $script:records['ColdRecord']=$savedCold
    $script:records['UnlockRecord']=$script:corruptRecord
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($null -eq $col.attempt -and (Test-Path (Join-Path $last.FullName 'second-shape\UnlockRecord.bin'))) 'A corrupt record was decoded or lost'
    Write-Host 'PASS: an undecodable attempt record is preserved raw and reported as absent, never smoothed over'
    $script:records['UnlockRecord']=$script:goodRecord
    $script:mockPython=$false
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($null -eq $col.attempt -and (Test-Path (Join-Path $last.FullName 'second-shape\UnlockRecord.bin'))) 'Missing Python lost the raw record or fabricated a decode'
    Write-Host 'PASS: without Python the raw record is kept and no decode is claimed'
    $script:mockPython=$true;$script:mockMode=4
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.mode_still_armed -and $script:mockMode -eq 4) 'Collection changed or misreported an unspent token'
    Write-Host 'PASS: an unspent token is reported as still armed and left untouched'
    $script:mockMode=0
    # The marker file: kept as it is, and compared with the arm.
    $marker=Join-Path $testRoot 'Windows\System32\drivers\gpuunlock\UnlockAttempt.consumed'
    New-Item -ItemType Directory -Path (Split-Path -Parent $marker) -Force | Out-Null
    $armForMarker=Get-Content (Join-Path $run 'armed.json') -Raw|ConvertFrom-Json
    ('gpuunlock consumed '+$armForMarker.attempt_id+'0000000000000000') | Set-Content -LiteralPath $marker -Encoding ASCII -NoNewline
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.marker_present -and $col.marker_matches_arm -and (Test-Path (Join-Path $last.FullName 'UnlockAttempt.consumed.txt')) -and (Test-Path -LiteralPath $marker)) 'Marker of this arm was not kept and matched'
    'gpuunlock consumed 0000000000000001 0000000000000000' | Set-Content -LiteralPath $marker -Encoding ASCII -NoNewline
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.marker_present -and -not $col.marker_matches_arm) 'A marker of another attempt was matched to this arm'
    Write-Host 'PASS: Collect keeps the marker file and tells this arm''s marker from another attempt''s'
    # The two refusals of the token, from native records.
    foreach($case in @(@('unlock-not-durable.bin','token_not_durable','not_durable'),@('unlock-replay.bin','replay_refused','none'))) {
        $script:records['UnlockRecord']=[IO.File]::ReadAllBytes((Join-Path $validation ('host\'+$case[0])))
        Invoke-Model Collect ''
        $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
        Require ($col.attempt.stage -eq $case[1] -and $col.attempt.refusal -eq $case[2] -and $col.attempt.mode_written -and -not $col.attempt.token_consumed) "The $($case[1]) record is misreported"
        Require ($null -eq $col.attempt.engine_reported_success) 'A refusal was reported with an engine result'
    }
    Write-Host 'PASS: a token that could not be made durable and a refused replay are reported as such, without an engine result'
    # Corrected native records survive the entire collection/decoder path.
    foreach($case in @(@('unlock-transient-cleared.bin',$true),@('unlock-transient-moved.bin',$false),
                       @('unlock-durable-override.bin',$true),@('unlock-command-changed.bin',$false),
                       @('unlock-removed.bin','could not be read'),@('unlock-unknown-payload.bin',$false))) {
        $script:records['UnlockRecord']=[IO.File]::ReadAllBytes((Join-Path $validation ('host\'+$case[0])))
        Invoke-Model Collect ''
        $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
        Require ($col.attempt.stage -eq 'observed' -and $col.attempt.configuration_unchanged -eq $case[1]) "Corrected record misreported: $($case[0])"
        if($case[0] -eq 'unlock-durable-override.bin') {
            Require ($col.attempt.token_durable -and $col.attempt.undurable_accepted) 'Durable replay-risk override was lost'
        }
        if($case[0] -eq 'unlock-unknown-payload.bin') {
            Require ($col.attempt.unknown_differences -eq 1 -and $col.attempt.vendor_differences -eq 0) 'Unknown ownership was relabeled vendor'
        }
    }
    Write-Host 'PASS: corrected transient, override, Command, removal and unknown-owner native records remain truthful through Collect'
    # Real policy-4 native records plus a binary journal go through Collect.
    . (Join-Path $root 'windows\boot_retry.ps1')
    $retryStartup=[IO.File]::ReadAllBytes((Join-Path $validation 'host\startup-retry.bin'))
    $retryRecord=[IO.File]::ReadAllBytes((Join-Path $validation 'host\unlock-retry.bin'))
    $retryJournal=New-RetryJournal 324478056 2252516576 ([BitConverter]::ToUInt32($retryRecord,24)) ([BitConverter]::ToUInt32($retryRecord,28))
    foreach($pair in @(@(8,5),@(9,[BitConverter]::ToUInt32($retryStartup,60)),@(10,[BitConverter]::ToUInt32($retryStartup,64)),
                       @(11,[BitConverter]::ToUInt32($retryRecord,16)),@(12,[BitConverter]::ToUInt32($retryRecord,20)))){
        [BitConverter]::GetBytes([uint32]$pair[1]).CopyTo($retryJournal,[int]$pair[0]*4)
    }
    [BitConverter]::GetBytes([uint32](Get-RetryChecksum $retryJournal)).CopyTo($retryJournal,60)
    $retryInfo=Read-RetryJournal $retryJournal
    $script:records['AutoBootEnabled']=[uint32]1;$script:records['BootRetryJournal']=$retryJournal
    $script:records['AutoBootState']=ConvertTo-Json -InputObject @{schema=2;driver_version='0.10.8.0';phase='pending';retry_max=5;
        retry_session_id=$retryInfo.session_id;pending_attempt_id='1111222233334444';arm_hex=$retryInfo.arm_hex;
        armed_in_boot_utc='2026-11-27T00:00:00Z';armed_utc='2026-11-27T01:00:00Z'} -Compress
    $script:records['UnlockRecord']=$retryRecord
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require ($col.auto_boot_state.schema -eq 2 -and $col.auto_boot_state.retry_remaining -eq 0 -and $col.attempt.matches_arm -and
        (Test-Path -LiteralPath (Join-Path $last.FullName 'BootRetryJournal.bin'))) 'Retry budget/journal/current attempt lost in Collect'
    Write-Host 'PASS: policy-4 collection preserves the native journal, remaining budget and actual fifth-attempt pairing'
    $script:records['UnlockRecord']=$script:goodRecord
    Invoke-Model Collect ''
    $last=Last-Collection;$col=Get-Content (Join-Path $last.FullName 'collection.json') -Raw|ConvertFrom-Json
    Require (-not $col.attempt.matches_arm -and $col.attempt.record_provenance -like 'HISTORICAL OR UNPAIRED*') 'Old success record promoted to current retry attempt'
    Write-Host 'PASS: historical engine success remains explicitly unpaired in a new retry session'
    $script:records.Remove('AutoBootEnabled');$script:records.Remove('AutoBootState');$script:records.Remove('BootRetryJournal')
    $script:denyBundle=$true;$script:mockDeviceHealthy=$false;$script:mockMode=4
    Invoke-Model Remove
    Require (($script:events -join ',') -eq 'mode=0,pnp /delete-driver oem900.inf /uninstall') 'Recovery had trust or health dependencies, or removed more than the exact INF'
    Require ((Test-Path (Join-Path $run 'UnlockAttempt.consumed.txt')) -and -not (Test-Path -LiteralPath $marker)) 'Remove did not keep and remove the marker'
    Write-Host 'PASS: Remove disarms, keeps and removes the marker, and removes only the exact INF, without trust or health dependencies'
    Require ((Test-Path -LiteralPath $target)) 'Remove deleted the firmware files'
    Write-Host 'PASS: Remove leaves the inert firmware files in place'
    Require (-not (Test-Path -LiteralPath (Join-Path $validation 'unlock-attempt-0108-run'))) 'Actual operator run directory created'
    Write-Host 'PASS: no actual operator run directory was created'
} finally {$env:windir=$oldWindir}
Write-Host "PASS: operator model at $testRoot"
