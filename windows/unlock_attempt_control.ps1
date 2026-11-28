# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Operator actions for the single unlock attempt (Parameters\Mode = 4).
# Packaging never executes Stage, StageFirmware, InstallInert, Arm, Disarm,
# Collect or Remove. No automatic shutdown or restart.
#
# Order: VerifyFiles (unsigned) or Verify (signed) -> StageFirmware -> Stage ->
# InstallInert -> [check displays, Collect] -> Arm -> restart -> Collect ->
# Disarm or Remove. One armed restart at a time; never arm twice.
#
# The token. At the first Fill the driver writes Mode=0 and makes that durable
# before it touches the GPU: by a registry flush, or, where the hive refuses
# one that early in boot, by a small file written through to the disk:
#   System32\drivers\gpuunlock\UnlockAttempt.consumed
# Without one of the two the engine does not run, unless Arm was given
# -AcceptReplayRisk: then a crash before Mode=0 reaches disk can repeat the
# attempt at the next load, for as long as the arm is fresh.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('VerifyFiles','Verify','Stage','StageFirmware','InstallInert','Arm','Disarm','Collect','Remove','EnableBoot','DisableBoot','BootStatus','BootHealth','ResetBoot','ReplenishBudget')][string]$Action,
    [ValidateSet('Unspecified','InertInstall','AttemptBoot')][string]$BootProvenance = 'Unspecified',
    [ValidateSet('Unreported','Normal','Failed','Unknown')][string]$DisplayStatus = 'Unreported',
    [string]$FirmwareSource,
    [switch]$AcceptReplayRisk,
    [string]$RunDirectory = '',
    [string]$GpuInstanceId = '',
    [string]$SignerThumbprint = ''
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Import-Module Microsoft.PowerShell.Utility -ErrorAction Stop
$bundle = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($RunDirectory)) { $RunDirectory = Join-Path $bundle 'run' }
$gpu = $GpuInstanceId
$serviceKey = 'Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters'
# The device scope the framework returns is its Device Parameters key. An
# earlier probe wrote beneath a doubled name; both shapes are read.
$scope = "Registry::HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Enum\$gpu\Device Parameters"
$statusKeys = @("$scope\GpuUnlockStatus", "$scope\Device Parameters\GpuUnlockStatus")
$inf = Join-Path $bundle 'package\gpuunlock_pnp.inf'
$publishedFile = Join-Path $RunDirectory 'published-inf.txt'
$armFile = Join-Path $RunDirectory 'armed.json'
$firmwareManifestFile = Join-Path $bundle 'firmware-manifest.json'
$firmwareTarget = Join-Path $env:windir 'System32\drivers\gpuunlock\610.43.03'
# The token's second store. The same path the driver writes (pnp_os.h).
$markerFile = Join-Path $env:windir 'System32\drivers\gpuunlock\UnlockAttempt.consumed'
$thumb = $SignerThumbprint.ToUpperInvariant()
$driverVersion = '0.10.8.0'
$freshnessSeconds = 300
$tokenPolicy = 'registry flush or write-through marker; the engine refuses without one unless the arm accepts it'
# Earlier cold-admission packages of this experiment. They are left in place;
# anything else published under our INF names stops every action here.
$retainedInfHashes = @(
    'f9ea91c23090b9c21119ec5d69c77e5f731d96c6395723f3e13e6e08e0f3ca47',	# 0.9.1.0
    '4275dfe6850ff2a23520d6eb40d3fa9d95fc7fa87cd55c09ded071c1863da38b',	# 0.9.2.0
    '971a25c2f96da034ee381f3253c0622d7d02d56dbd05f4f1cfc226520ba00e88',	# 0.9.3.0
    '3b17d56391a89d9592e76e2d67488ecb1a38e91022f45475e82cafbe63f64a68'	# 0.9.4.0
)

function Get-Sha([string]$File) { (Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash.ToLowerInvariant() }
function Assert-Administrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    if (-not ([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Open PowerShell as Administrator, then rerun this action'
    }
}
function Assert-ManifestFiles($Manifest) {
    if ($Manifest.persistent_arming_revision -ne 5 -or $Manifest.boot_policy_schema -ne 2 -or 'BootPolicy.ps1' -notin $Manifest.files.name -or 'BootRetry.ps1' -notin $Manifest.files.name -or $Manifest.mode -ne 4 -or $Manifest.driver_version -ne $driverVersion -or
        $Manifest.attempts_per_load -ne 1 -or $Manifest.arm_freshness_seconds -ne $freshnessSeconds -or
        $Manifest.hive_flush_policy -ne 'none in a load that read Mode=4 except the token itself' -or
        $Manifest.token_durability -ne $tokenPolicy -or
        $Manifest.configuration_writes -ne 'cold span Command word plus guarded same-attempt MSI replay after completed reset') {
        throw 'Unexpected unlock-attempt package manifest'
    }
    foreach ($item in $Manifest.files) {
        $file = [IO.Path]::GetFullPath((Join-Path $bundle $item.name))
        if (-not $file.StartsWith($bundle + '\', [StringComparison]::OrdinalIgnoreCase) -or -not (Test-Path -LiteralPath $file -PathType Leaf) -or
            (Get-Sha $file) -ne $item.sha256) {
            throw "Package file changed or missing: $($item.name)"
        }
    }
}
function Assert-Bundle {
    if($thumb -notmatch '^[A-F0-9]{40}$'){throw 'Pass the exact trusted certificate thumbprint with -SignerThumbprint'}
    $manifest = Get-Content -LiteralPath (Join-Path $bundle 'signing-manifest.json') -Raw | ConvertFrom-Json
    Assert-ManifestFiles $manifest
    if ($manifest.certificate_thumbprint -ne $thumb) { throw 'Unexpected signer in the package manifest' }
    foreach ($name in @('gpuunlock_pnp.sys','gpuunlock_pnp.cat')) {
        $sig = Get-AuthenticodeSignature -LiteralPath (Join-Path $bundle "package\$name")
        if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Thumbprint -ne $thumb) { throw "Invalid signature: $name" }
    }
    foreach ($store in @('LocalMachine\Root','LocalMachine\TrustedPublisher')) {
        if (-not (Test-Path -LiteralPath "Cert:\$store\$thumb")) { throw "Existing signing trust missing from $store; stop here" }
    }
}
function Assert-FirmwareManifest {
    # Assign first: Windows PowerShell pipes a JSON array as one object.
    $parsed = Get-Content -LiteralPath $firmwareManifestFile -Raw | ConvertFrom-Json
    $entries = @($parsed)
    if ($entries.Count -ne 5) { throw 'Expected five firmware files in the package manifest' }
    foreach ($name in @('gsp_ga10x.bin','booter_load_ga102.bin','v67-ga102-610.43.03.bin','gsp_boot_ga102.bin','gsp_boot_desc_ga102.bin')) {
        if ($name -notin $entries.name) { throw "Firmware manifest lacks $name" }
    }
    return $entries
}
function Assert-FirmwareSet([string]$Directory) {
    $entries = Assert-FirmwareManifest
    foreach ($entry in $entries) {
        $file = Join-Path $Directory $entry.name
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Firmware file missing in ${Directory}: $($entry.name)" }
        if ((Get-Item -LiteralPath $file).Length -ne $entry.bytes) { throw "Firmware file has the wrong size: $($entry.name)" }
        if ((Get-Sha $file) -ne $entry.sha256) { throw "Firmware file does not match the pinned SHA-256: $($entry.name)" }
    }
}
function Assert-NoConflictingPackage {
    $expected = Get-Sha $inf
    foreach ($driver in @(Get-WindowsDriver -Online)) {
        $original = [IO.Path]::GetFileName($driver.OriginalFileName)
        if ($original -eq 'gpuunlock_reset_probe.inf' -or
            ($original -eq 'gpuunlock_pnp.inf' -and (Get-Sha (Join-Path $env:windir "INF\$($driver.Driver)")) -notin (@($expected) + $retainedInfHashes))) {
            throw "Conflicting experimental package $($driver.Driver) ($original). Stop; do not remove or reinstall it automatically."
        }
    }
}
function Get-PublishedPackage {
    $expected = Get-Sha $inf
    $found = @(foreach ($driver in @(Get-WindowsDriver -Online)) {
        if ([IO.Path]::GetFileName($driver.OriginalFileName) -ne 'gpuunlock_pnp.inf') { continue }
        $name = [string]$driver.Driver
        if ($name -notmatch '^oem\d+\.inf$') { throw 'Unexpected published name' }
        if ((Get-Sha (Join-Path $env:windir "INF\$name")) -eq $expected) { $name }
    })
    if ($found.Count -ne 1) { throw "Expected one exact unlock INF, found $($found.Count)" }
    return [string]$found[0]
}
function Get-RecoveryPackage {
    # Works without DISM, signing trust, Python, healthy PnP or a valid manifest.
    $name = (Get-Content -LiteralPath $publishedFile -Raw).Trim()
    if ($name -notmatch '^oem\d+\.inf$' -or (Get-Sha (Join-Path $env:windir "INF\$name")) -ne (Get-Sha $inf)) {
        throw 'Saved recovery INF does not match this package; stop, do not guess an oem number'
    }
    return $name
}
function Invoke-Pnp([string[]]$Arguments, [string]$Log) {
    $output = & pnputil.exe @Arguments 2>&1; $code = $LASTEXITCODE
    $output | Out-File -LiteralPath (Join-Path $RunDirectory $Log) -Encoding utf8
    $output | ForEach-Object { Write-Host $_ }
    if ($code -notin @(0,3010)) { throw "PnPUtil failed: $code; see $Log" }
    if ($code -eq 3010) { Write-Warning 'Restart required. Do not arm. Finish the inert installation, restart if required, and collect before continuing.' }
    return $code
}
function ConvertTo-Dword([uint32]$Value) {
    # Windows PowerShell 5.1 reads 0x80000000 as a negative Int32, so the
    # boundaries are written as positive numbers here.
    if ($Value -ge 2147483648) { return [int]([int64]$Value - 4294967296) }
    return [int]$Value
}
function ConvertFrom-Dword($Value) { [uint32]([int64]$Value -band 4294967295L) }
function Set-Dword([string]$Name, [uint32]$Value) {
    New-ItemProperty -LiteralPath $serviceKey -Name $Name -PropertyType DWord -Value (ConvertTo-Dword $Value) -Force | Out-Null
}
function Get-Dword([string]$Name) { ConvertFrom-Dword (Get-ItemPropertyValue -LiteralPath $serviceKey -Name $Name) }
function Flush-ServiceKey {
    $key = Get-Item -LiteralPath $serviceKey
    try { $key.Flush() } finally { $key.Close() }
}
function Set-Mode([int]$Mode) {
    if (-not (Test-Path -LiteralPath $serviceKey)) { New-Item -Path $serviceKey -Force | Out-Null }
    Set-Dword 'Mode' $Mode
    Flush-ServiceKey
    if ((Get-Dword 'Mode') -ne $Mode) { throw 'Mode readback failed' }
}
function Open-RegistryReadOnly([string]$LiteralPath) {
    $prefix = 'Registry::HKEY_LOCAL_MACHINE\'
    if (-not $LiteralPath.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)) {
        throw 'Expected a literal LocalMachine registry path'
    }
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,
        [Microsoft.Win32.RegistryView]::Default)
    try { return $base.OpenSubKey($LiteralPath.Substring($prefix.Length),$false) }
    finally { $base.Dispose() }
}
function Get-OptionalRegistryValue([string]$LiteralPath,[string]$Name) {
    $key = Open-RegistryReadOnly $LiteralPath
    if ($null -eq $key) { return $null }
    try {
        # Missing values return null through the managed API. Access and IO
        # failures still propagate; binary arrays stay intact.
        $value = $key.GetValue($Name,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        if ($null -eq $value) { return $null }
        return ,$value
    } finally { $key.Dispose() }
}
function Save-Startup([string]$Directory) {
    if (-not (Test-Path -LiteralPath $serviceKey)) { return }
    foreach ($name in @('StartupLatest','Startup0','Startup1','Startup2','Startup3','Startup4','Startup5','Startup6','Startup7')) {
        $value = Get-OptionalRegistryValue -LiteralPath $serviceKey -Name $name
        if ($null -ne $value) { [IO.File]::WriteAllBytes((Join-Path $Directory "$name.bin"),[byte[]]$value) }
    }
}
function Save-Raw([string]$Directory) {
    Save-Startup $Directory
    $shape = 0
    foreach ($key in $statusKeys) {
        $shape++
        if (-not (Test-Path -LiteralPath $key)) { continue }
        $target = $Directory
        if ($shape -gt 1) {
            $target = Join-Path $Directory 'second-shape'
            New-Item -ItemType Directory -Path $target -Force | Out-Null
        }
        Get-ItemProperty -LiteralPath $key | Format-List * | Out-File (Join-Path $target 'status.txt') -Encoding utf8
        foreach ($name in @('UnlockRecord','PciHandoffRecord','PciTeardownRecord','ColdRecord','Trial1','Trial2','Log')) {
            $value = Get-OptionalRegistryValue -LiteralPath $key -Name $name
            if ($null -ne $value) {
                [IO.File]::WriteAllBytes((Join-Path $target "$name.bin"), [byte[]]$value)
                if ($name -eq 'Log') {
                    [IO.File]::WriteAllText((Join-Path $target 'engine-log.txt'),[Text.Encoding]::UTF8.GetString([byte[]]$value).TrimEnd([char]0))
                }
            }
        }
    }
}
function Assert-Healthy {
    if ((Get-PnpDevice -InstanceId $gpu).Status -ne 'OK' -or
        (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_ProblemCode).Data -ne 0) {
        throw 'NVIDIA must be OK / problem 0 before this action'
    }
}
# The token's marker file, copied into the collection when there is one.
function Save-Marker([string]$Directory) {
    if (Test-Path -LiteralPath $markerFile -PathType Leaf) {
        $item = Get-Item -LiteralPath $markerFile
        Copy-Item -LiteralPath $markerFile -Destination (Join-Path $Directory 'UnlockAttempt.consumed.txt') -Force
        [ordered]@{ last_write_utc=$item.LastWriteTimeUtc.ToString('o'); bytes=$item.Length } |
            ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Directory 'UnlockAttempt.consumed.json') -Encoding utf8
    }
}
# The marker as text, or $null when there is none.
function Get-MarkerText {
    if (-not (Test-Path -LiteralPath $markerFile -PathType Leaf)) { return $null }
    return ((Get-Content -LiteralPath $markerFile -Raw -Encoding ASCII) -replace "`0.*$", '').Trim()
}
function Initialize-Marker([string]$AttemptId,[string]$ArmHex) {
    if ($AttemptId -notmatch '^[0-9a-f]{16}$' -or $ArmHex -notmatch '^[0-9a-f]{16}$') { throw 'Invalid prepared-marker identity' }
    $bytes=[byte[]]::new(64)
    $text=[Text.Encoding]::ASCII.GetBytes('gpuunlock prepared '+$AttemptId+$ArmHex)
    [Array]::Copy($text,$bytes,$text.Length)
    if (-not [IO.Directory]::Exists([IO.Path]::GetDirectoryName($markerFile))) { throw 'Marker directory missing; stage firmware first' }
    $stream=[IO.FileStream]::new($markerFile,[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None,4096,[IO.FileOptions]::WriteThrough)
    try {
        $stream.SetLength(64); $stream.Position=0; $stream.Write($bytes,0,64)
        $stream.Flush($true)
        $stream.Position=0; $check=[byte[]]::new(64); $read=0
        while ($read -lt 64) { $n=$stream.Read($check,$read,64-$read); if ($n -eq 0) { break }; $read+=$n }
        if ($stream.Length -ne 64 -or $read -ne 64 -or [Convert]::ToBase64String($check) -ne [Convert]::ToBase64String($bytes)) {
            throw 'Prepared marker readback failed'
        }
    } finally { $stream.Dispose() }
    return [ordered]@{file=$markerFile;bytes=64;flushed_to_disk=$true;sha256=(Get-Sha $markerFile)}
}
function Save-BootDiagnostics([string]$Directory,[datetime]$Since) {
    # Bounded read-only evidence; missing logs and dump directories never
    # prevent preserving records or a later explicit Disarm.
    $startUtc=$Since.ToUniversalTime(); $endUtc=[DateTime]::UtcNow
    $xpath="*[System[TimeCreated[@SystemTime >= '$($startUtc.ToString('yyyy-MM-ddTHH:mm:ss.fffffffZ'))' and @SystemTime <= '$($endUtc.ToString('yyyy-MM-ddTHH:mm:ss.fffffffZ'))']]]"
    $logs=[ordered]@{
        'System'='system-events.json'; 'Application'='application-events.json'
        'Microsoft-Windows-Kernel-PnP/Configuration'='pnp-configuration-events.json'
        'Microsoft-Windows-Kernel-PnP/Device Management'='pnp-device-management-events.json'
        'Microsoft-Windows-Kernel-PnP/Driver Watchdog'='pnp-driver-watchdog-events.json'
        'Microsoft-Windows-WerKernel/Operational'='wer-kernel-events.json'
        'Microsoft-Windows-Kernel-Boot/Operational'='kernel-boot-events.json'
    }
    $index=@()
    foreach($log in $logs.Keys) {
        try {
            $events=@(Get-WinEvent -LogName $log -FilterXPath $xpath -MaxEvents 512 -ErrorAction Stop)
            $rows=@($events | ForEach-Object {
                $xml=$_.ToXml(); $utc=[DateTimeOffset]::Parse(([xml]$xml).Event.System.TimeCreated.SystemTime).UtcDateTime
                if($utc -lt $startUtc -or $utc -gt $endUtc){throw 'Event outside requested UTC window'}
                [ordered]@{utc=$utc.ToString('o');id=$_.Id;provider=$_.ProviderName;level=$_.LevelDisplayName
                    record_id=$_.RecordId;message=$_.Message;xml=$xml}
            })
            ConvertTo-Json -InputObject $rows -Depth 5 | Set-Content (Join-Path $Directory $logs[$log]) -Encoding utf8
            $index += [ordered]@{log=$log;file=$logs[$log];count=$events.Count;possibly_truncated=($events.Count -eq 512);error=$null}
        } catch {
            $index += [ordered]@{log=$log;file=$null;count=0;possibly_truncated=$false;error=$_.Exception.Message}
        }
    }
    [ordered]@{start_utc=$startUtc.ToString('o');end_utc=$endUtc.ToString('o');xpath=$xpath;max_events_per_log=512;logs=$index} |
        ConvertTo-Json -Depth 6 | Set-Content (Join-Path $Directory 'event-index.json') -Encoding utf8
    foreach ($folder in @('LiveKernelReports\WATCHDOG','Minidump')) {
        try {
            $path=Join-Path $env:windir $folder
            if (Test-Path -LiteralPath $path) {
                @(Get-ChildItem -LiteralPath $path -File -ErrorAction Stop | Where-Object LastWriteTimeUtc -ge $Since.ToUniversalTime() |
                    Select-Object FullName,Length,CreationTimeUtc,LastWriteTimeUtc) |
                    ConvertTo-Json -Depth 4 | Set-Content (Join-Path $Directory (($folder -replace '\\','-')+'-files.json')) -Encoding utf8
            }
        } catch { $_ | Out-String | Add-Content (Join-Path $Directory 'diagnostics-errors.txt') }
    }
}
function Write-RecoveryCommands([string]$Published) {
    @(
        "Unlock attempt $driverVersion only: $Published",
        "Source INF SHA256: $(Get-Sha $inf)",
        "Disarm: reg add HKLM\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters /v Mode /t REG_DWORD /d 0 /f",
        "Remove: pnputil /delete-driver $Published /uninstall",
        'Disable automatic arming first: reg add HKLM\SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters /v AutoBootEnabled /t REG_DWORD /d 0 /f',
        'Task: schtasks /Change /TN GpuUnlock-0.10.8-BootHealth /DISABLE',
        'For WinRE use UNLOCK-ATTEMPT-RECOVERY.txt: load the installed SYSTEM hive and use Select\Current, never WinRE HKLM\SYSTEM.',
        "Firmware files stay in $firmwareTarget and are inert without the driver.",
        "The token's marker stays as $markerFile. It is inert without the driver; Arm replaces it."
    ) | Set-Content -LiteralPath (Join-Path $RunDirectory 'RECOVERY-COMMANDS.txt') -Encoding ASCII
}

if($Action -in @('Stage','StageFirmware','InstallInert','Arm','Collect','EnableBoot','BootHealth','ReplenishBudget')){
    if($gpu -notmatch '^PCI\\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\\[A-Za-z0-9_&]+$'){throw 'Pass the exact supported NVIDIA instance with -GpuInstanceId'}
}
if ($Action -eq 'VerifyFiles') {
    Assert-ManifestFiles (Get-Content -LiteralPath (Join-Path $bundle 'unsigned-manifest.json') -Raw | ConvertFrom-Json)
    Assert-FirmwareManifest | Out-Null
    Write-Host "PASS: unsigned $driverVersion package files match their recorded hashes. Nothing is signed, installed or loaded."
    exit 0
}
if ($Action -eq 'Verify') {
    Assert-Bundle
    Assert-FirmwareManifest | Out-Null
    Write-Host 'PASS: frozen file hashes, SYS/CAT signatures, expected signer and existing machine trust. No install or device action.'
    exit 0
}
Assert-Administrator
New-Item -ItemType Directory -Path $RunDirectory -Force | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'

if ($Action -in @('EnableBoot','DisableBoot','BootStatus','BootHealth','ResetBoot','ReplenishBudget')) {
    . (Join-Path $bundle 'BootPolicy.ps1')
    switch($Action){
        'EnableBoot' { Enable-BootPolicy }
        'DisableBoot' { Invoke-BootLocked { Stop-BootEnrollment 'operator disabled automatic boot unlock' } }
        'BootStatus' { Assert-Bundle; [ordered]@{enabled=(Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled');state=(Get-BootState);mode=(Get-Dword Mode);data=$bootData} | ConvertTo-Json -Depth 8 }
        'BootHealth' { Invoke-BootHealth }
        'ReplenishBudget' { Invoke-ReplenishBudget }
        'ResetBoot' { Reset-BootEnrollment }
    }
    exit 0
}
if ($Action -eq 'Disarm') {
    if((Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled') -eq 1){
        . (Join-Path $bundle 'BootPolicy.ps1')
        Invoke-BootLocked { Stop-BootEnrollment 'operator disarmed' }
    } else { Set-Mode 0 }
    Write-Host 'Mode=0 written, flushed and verified on the disk for subsequent driver loads. No device restart. A restart is still needed for a driver that is already loaded.'
    exit 0
}
if ($Action -eq 'StageFirmware') {
    Assert-FirmwareManifest | Out-Null
    if (-not $FirmwareSource) { throw 'Pass -FirmwareSource <directory holding the five pinned 610.43.03 files>' }
    $source = [IO.Path]::GetFullPath($FirmwareSource)
    Assert-FirmwareSet $source
    New-Item -ItemType Directory -Path $firmwareTarget -Force | Out-Null
    $entries = Assert-FirmwareManifest
    foreach ($entry in $entries) {
        $partial = Join-Path $firmwareTarget ($entry.name + '.new')
        Copy-Item -LiteralPath (Join-Path $source $entry.name) -Destination $partial -Force
        if ((Get-Sha $partial) -ne $entry.sha256) { Remove-Item -LiteralPath $partial -Force; throw "Copy damaged: $($entry.name)" }
        Move-Item -LiteralPath $partial -Destination (Join-Path $firmwareTarget $entry.name) -Force
    }
    Assert-FirmwareSet $firmwareTarget
    [ordered]@{ staged_utc=(Get-Date).ToUniversalTime().ToString('o'); target=$firmwareTarget; source=$source
        files=@($entries | ForEach-Object { [ordered]@{ name=$_.name; bytes=$_.bytes; sha256=$_.sha256 } }) } |
        ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $RunDirectory 'firmware-staged.json') -Encoding utf8
    Write-Host "Five firmware files copied to $firmwareTarget and verified against their pinned hashes. No device action."
    exit 0
}
if ($Action -eq 'Remove') {
    if((Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled') -eq 1){
        . (Join-Path $bundle 'BootPolicy.ps1')
        Invoke-BootLocked { Stop-BootEnrollment 'operator removing exact package' }
    }
    Set-Mode 0
    $published = Get-RecoveryPackage
    try { Save-Raw $RunDirectory } catch { Write-Warning $_ }
    Save-Marker $RunDirectory
    if (Test-Path -LiteralPath $markerFile) { Remove-Item -LiteralPath $markerFile -Force }
    $null = Invoke-Pnp @('/delete-driver',$published,'/uninstall') "remove-$stamp.txt"
    Write-Host "Removed only the exact $driverVersion INF, and the token's marker. Earlier cold packages are retained with Mode=0. Reboot only if required. Firmware files were left in place."
    exit 0
}
if ($Action -eq 'Stage') {
    Assert-Bundle; Assert-NoConflictingPackage; Assert-Healthy
    $null = Invoke-Pnp @('/add-driver',$inf) "stage-$stamp.txt"
    $published = Get-PublishedPackage
    $published | Set-Content -LiteralPath $publishedFile -Encoding ASCII
    Write-RecoveryCommands $published
    Write-Host "Staged only. Exact recovery INF saved: $published. Next separate action: InstallInert."
    exit 0
}
if ($Action -eq 'InstallInert') {
    if((Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled') -eq 1){throw 'DisableBoot before installing inert'}
    Assert-Bundle; Assert-NoConflictingPackage; Assert-Healthy
    if ((Get-RecoveryPackage) -ne (Get-PublishedPackage)) { throw 'Recovery package mismatch' }
    if (Test-Path -LiteralPath $armFile) { throw 'An attempt was already armed in this run directory; do not repeat it' }
    Set-Mode 0
    $saved = Join-Path $RunDirectory "before-install-$stamp"; New-Item -ItemType Directory -Path $saved | Out-Null; Save-Raw $saved
    $code = Invoke-Pnp @('/add-driver',$inf,'/install') "install-inert-$stamp.txt"
    [ordered]@{ published_inf=(Get-RecoveryPackage); reboot_required=($code -eq 3010); installed_utc=(Get-Date).ToUniversalTime().ToString('o') } |
        ConvertTo-Json | Set-Content (Join-Path $RunDirectory 'inert-install.json') -Encoding utf8
    Write-Host 'Installed with Mode=0. Check the displays and Collect -BootProvenance InertInstall. Do not arm until the inert stack is verified.'
    exit 0
}
if ($Action -eq 'Arm') {
    if((Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled') -eq 1){throw 'DisableBoot before making a manual one-shot arm'}
    Assert-Bundle; Assert-NoConflictingPackage; Assert-Healthy
    if (-not (Test-Path -LiteralPath (Join-Path $RunDirectory 'inert-install.json'))) { throw 'InstallInert must complete first' }
    if (Test-Path -LiteralPath $armFile) { throw 'This run was already armed. Do not repeat it; collect, disarm or remove, and review.' }
    if ((Get-Dword 'Mode') -ne 0) { throw 'Expected inert Mode=0' }
    Assert-FirmwareSet $firmwareTarget
    $published = Get-RecoveryPackage
    $stack = & pnputil.exe /enum-devices /instanceid $gpu /drivers /services /stack 2>&1
    $stackText = $stack | Out-String
    # Mode 0 returns from AddDevice without creating a filter device, so
    # neither an attached filter nor a Running state is required here. Check
    # the selected extension header, not merely a matching-driver entry.
    $selected = '(?im)^\s*Extension Driver Names:\s*' + [regex]::Escape($published) + '\s*$'
    if ($LASTEXITCODE -ne 0 -or $stackText -notmatch $selected) { throw 'Exact unlock INF is not the selected extension' }
    if ($stackText -match 'GpuUnlock(?:ResetProbe|MseProbe|Observer|Readiness)\b') { throw 'An older experimental service is still attached' }
    $stack | Out-File (Join-Path $RunDirectory 'inert-stack-before-arm.txt') -Encoding utf8
    $service = Get-CimInstance Win32_SystemDriver -Filter "Name='GpuUnlockPnp'"
    if (-not $service -or $service.State -notin @('Stopped','Running')) { throw 'Service is absent or transitioning; stop before arming' }
    $image = ([string]$service.PathName).Trim('"') -replace '^\\SystemRoot', $env:windir
    $image = $image -replace '^\\\?\?\\',''
    if (-not (Test-Path -LiteralPath $image) -or (Get-Sha $image) -ne (Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys'))) {
        throw 'Installed service image does not match the signed unlock image'
    }
    $before = Join-Path $RunDirectory 'before-arm'; New-Item -ItemType Directory -Path $before -Force | Out-Null; Save-Raw $before
    # Commit inert mode before replacing an older replay-protection marker.
    Set-Mode 0
    Save-Marker $before
    # Remove only this experiment's stale status, so a missing new record is
    # visible. No other device or probe key is touched.
    foreach ($key in $statusKeys) {
        if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse }
    }
    foreach ($name in @('StartupTrial1','StartupTrial2')) {
        if ($null -ne (Get-OptionalRegistryValue -LiteralPath $serviceKey -Name $name)) {
            Remove-ItemProperty -LiteralPath $serviceKey -Name $name
        }
    }
    $boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
    $nonce = [byte[]]::new(8); $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $rng.GetBytes($nonce) } finally { $rng.Dispose() }
    $lo = [BitConverter]::ToUInt32($nonce,0); $hi = [BitConverter]::ToUInt32($nonce,4)
    if (($lo -bor $hi) -eq 0) { throw 'Invalid attempt identity; remain disarmed' }
    $armed = [DateTime]::UtcNow
    $filetime = $armed.ToFileTime()
    $armLo = [uint32]($filetime -band 4294967295L)
    $armHi = [uint32](($filetime -shr 32) -band 4294967295L)
    # 0: the engine runs only if the driver made its token durable. 1: the
    # operator accepted that a crash can repeat the attempt.
    $policy = if ($AcceptReplayRisk) { 1 } else { 0 }
    $attemptId=('{0:x8}{1:x8}' -f $hi,$lo)
    $armHex=('{0:x8}{1:x8}' -f $armHi,$armLo)
    try { $markerPrepared=Initialize-Marker $attemptId $armHex }
    catch { throw "Marker preparation failed; Mode stays 0: $($_.Exception.Message)" }
    # Identity, arming time and policy are durable first. Only then does
    # Mode=4 make them an armed attempt: a crash between the two leaves the
    # driver inert.
    Set-Dword 'AttemptPolicy' $policy
    Set-Dword 'AttemptLo' $lo
    Set-Dword 'AttemptHi' $hi
    Set-Dword 'ArmLo' $armLo
    Set-Dword 'ArmHi' $armHi
    Flush-ServiceKey
    if ((Get-Dword 'AttemptPolicy') -ne $policy -or (Get-Dword 'AttemptLo') -ne $lo -or (Get-Dword 'AttemptHi') -ne $hi -or
        (Get-Dword 'ArmLo') -ne $armLo -or (Get-Dword 'ArmHi') -ne $armHi) {
        throw 'Attempt identity, arming time or policy readback failed; Mode stays 0'
    }
    [ordered]@{ armed_utc=$armed.ToString('o'); armed_filetime=$filetime; armed_in_boot_utc=$boot; published_inf=$published
        signed_image_sha256=(Get-Sha $image); attempt_id=$attemptId; attempts=1; policy=$policy
        marker_prepared=$markerPrepared
        accept_replay_risk=[bool]$AcceptReplayRisk
        arm_freshness_seconds=$freshnessSeconds; token_consumption_point='first cold Fill, before any GPU write' } |
        ConvertTo-Json | Set-Content -LiteralPath $armFile -Encoding utf8
    Set-Mode 4
    Write-Host "Armed for ONE attempt at the next driver load, and only if that load happens within $([int]($freshnessSeconds/60)) minutes of $($armed.ToString('o'))."
    if ($AcceptReplayRisk) {
        Write-Warning 'Armed to run even if the driver cannot make its token durable. A crash before Mode=0 reaches the disk can then repeat the attempt, for these minutes.'
    } else {
        Write-Host 'The engine runs only if the driver made its token durable (registry flush or marker file); otherwise the record says so and nothing is touched.'
    }
    Write-Host 'Restart now (a Fast-Startup shutdown resumes the kernel and loads nothing). After the boot: check the displays, Collect, then Disarm or Remove.'
    exit 0
}
if ($Action -eq 'Collect') {
    $dir = Join-Path $RunDirectory "collect-$stamp"; New-Item -ItemType Directory -Path $dir | Out-Null
    Save-Raw $dir
    $device = Get-PnpDevice -InstanceId $gpu
    $problem = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_ProblemCode).Data
    $problemStatus=$null
    try { $problemStatus='0x{0:x8}' -f (ConvertFrom-Dword (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_ProblemStatus).Data) } catch { }
    $device | Format-List Status,FriendlyName,InstanceId | Out-File (Join-Path $dir 'device.txt') -Encoding utf8
    $problem | Set-Content (Join-Path $dir 'problem-code.txt') -Encoding ASCII
    $null = Invoke-Pnp @('/enum-devices','/instanceid',$gpu,'/drivers','/services','/stack') "stack-$stamp.txt"
    $smi = Get-Command nvidia-smi.exe -ErrorAction SilentlyContinue; $smiCode = -1
    if ($smi) {
        $response = & $smi.Source --query-gpu=pci.bus_id,name,driver_version --format=csv,noheader 2>&1; $smiCode=$LASTEXITCODE
        $response | Out-File (Join-Path $dir 'nvidia-smi.txt') -Encoding utf8
    }
    $python = Get-Command python -ErrorAction SilentlyContinue
    if ($python -and (Test-Path -LiteralPath (Join-Path $bundle 'decode_startup.py'))) {
        foreach ($receipt in @(Get-ChildItem -LiteralPath $dir -Filter 'Startup*.bin' -File)) {
            & $python.Source (Join-Path $bundle 'decode_startup.py') $receipt.FullName --json |
                Out-File -LiteralPath (Join-Path $dir ($receipt.BaseName+'.json')) -Encoding utf8
            if ($LASTEXITCODE -ne 0) { Write-Warning "Startup decoding failed: $($receipt.Name); raw preserved" }
        }
    }
    $raw = Join-Path $dir 'UnlockRecord.bin'
    if (-not (Test-Path -LiteralPath $raw) -and (Test-Path -LiteralPath (Join-Path $dir 'second-shape\UnlockRecord.bin'))) {
        $raw = Join-Path $dir 'second-shape\UnlockRecord.bin'
    }
    $record = $null; $recordShape = 'absent'
    if (Test-Path -LiteralPath $raw) {
        $recordShape = if ($raw -like '*second-shape*') { 'doubled Device Parameters' } else { 'Device Parameters' }
        if ($python) {
            & $python.Source (Join-Path $bundle 'decode_unlock_attempt.py') $raw --json | Out-File (Join-Path $dir 'unlock-decoded.json') -Encoding utf8
            if ($LASTEXITCODE -eq 0) { $record = Get-Content (Join-Path $dir 'unlock-decoded.json') -Raw | ConvertFrom-Json }
            else { Write-Warning 'Raw attempt record preserved; decoding failed. No success claim.' }
        } else { Write-Warning 'Python unavailable; raw attempt record preserved without decoding.' }
    }
    $admission = $false
    # Never borrow handoff diagnostics from the other device-key shape.
    # Identity and final image differences must agree with the selected GULK.
    $handoff = $null; $handoffStatus = 'absent'; $handoffSummary = $null
    $handoffRaw = Join-Path (Split-Path -Parent $raw) 'PciHandoffRecord.bin'
    if (Test-Path -LiteralPath $handoffRaw) {
        $handoffStatus = 'decoder_unavailable'
        if ($python -and (Test-Path -LiteralPath (Join-Path $bundle 'decode_pci_handoff.py'))) {
            & $python.Source (Join-Path $bundle 'decode_pci_handoff.py') $handoffRaw --json |
                Out-File (Join-Path $dir 'pci-handoff-decoded.json') -Encoding utf8
            if ($LASTEXITCODE -eq 0) {
                $handoff = Get-Content (Join-Path $dir 'pci-handoff-decoded.json') -Raw | ConvertFrom-Json
                $paired = ($null -ne $record -and $handoff.attempt_id -eq $record.attempt_id)
                if ($paired) {
                    if ($handoff.admission_status -ne 0) {
                        $paired = ($record.stage_name -eq 'snapshot' -and $record.snapshot_status -eq $handoff.admission_status -and $record.snapshot_bytes -eq 0)
                    } else { $paired = ($handoff.snapshot_bytes -eq $record.snapshot_bytes) }
                }
                if ($paired -and ($handoff.image_valid -band 4)) {
                    $paired = ($handoff.final_differences -eq $record.final_differences -and
                        $handoff.command_final -eq $record.command_final)
                    foreach ($row in @($record.differences)) {
                        $matches = @($handoff.differences | Where-Object { $_.offset -eq $row.offset -and $_.before -eq $row.before -and $_.after -eq $row.after })
                        if ($matches.Count -ne 1) { $paired = $false }
                    }
                }
                $handoffStatus = if ($paired) { 'decoded' } else { 'mismatched' }
                $handoffSummary = [ordered]@{ attempt_id=$handoff.attempt_id; matches_attempt_record=$paired
                    outcome=$handoff.outcome_name; status=$handoff.restore_status_hex; writes=$handoff.writes
                    msi_offset=('0x{0:x}' -f $handoff.offset); image_valid=$handoff.image_valid
                    msi_handoff_verified_in_record=($paired -and $handoff.msi_handoff_verified_in_record)
                    nvidia_start_verified=$false; rate_cap_removed_verified=$false }
                Write-Host "PCI/MSI handoff: $($handoff.outcome_name), $($handoff.restore_status_hex), writes=$($handoff.writes), paired=$paired; NVIDIA start remains separate."
            } else { $handoffStatus = 'failed'; Write-Warning 'PCI handoff decoding failed; raw preserved.' }
        }
    }
    $teardown=$null; $teardownSummary=$null; $teardownStatus='absent'
    $teardownRaw=Join-Path (Split-Path -Parent $raw) 'PciTeardownRecord.bin'
    if(Test-Path -LiteralPath $teardownRaw) {
        $teardownStatus='decoder_unavailable'
        if($python -and (Test-Path -LiteralPath (Join-Path $bundle 'decode_pci_teardown.py'))) {
            & $python.Source (Join-Path $bundle 'decode_pci_teardown.py') $teardownRaw --json |
                Out-File (Join-Path $dir 'pci-teardown-decoded.json') -Encoding utf8
            if($LASTEXITCODE -eq 0) {
                $teardown=Get-Content (Join-Path $dir 'pci-teardown-decoded.json') -Raw|ConvertFrom-Json
                $paired=($null -ne $record -and $teardown.attempt_id -eq $record.attempt_id -and
                    $teardown.requested_bytes -eq $record.snapshot_bytes)
                $addressDataMatch=$null; $enableAtRelease=$null; $enableAtHandoff=$null; $enableExpected=$null
                if($teardown.image_available -and $null -ne $teardown.msi) {
                    $enableAtRelease=[int][bool]$teardown.msi.enabled
                    $enableExpected=0 # Windows disables MSI before this release-time observation.
                }
                if($paired -and $teardown.image_available -and $null -ne $teardown.msi -and $teardown.msi.layout_valid -and
                    $null -ne $handoffSummary -and $handoffSummary.matches_attempt_record -and
                    $null -ne $handoff.msi_images.final -and $handoff.msi_images.final.layout_valid) {
                    $enableAtHandoff=[int][bool]$handoff.msi_images.final.enabled
                    $addressDataMatch=($teardown.msi.address_64_bit -eq $handoff.msi_images.final.address_64_bit -and
                        $teardown.msi.address_low_hex -eq $handoff.msi_images.final.address_low_hex -and
                        $teardown.msi.address_high_hex -eq $handoff.msi_images.final.address_high_hex -and
                        $teardown.msi.data_hex -eq $handoff.msi_images.final.data_hex)
                }
                $teardownStatus=if($paired){'decoded'}else{'mismatched'}
                $teardownSummary=[ordered]@{attempt_id=$teardown.attempt_id;matches_attempt_record=$paired
                    phase=$teardown.phase;time_utc=$teardown.time_utc;boot_utc=$teardown.boot_utc;collection_boot_matches=$false
                    image_available=$teardown.image_available;read_status=$teardown.read_status_hex
                    unavailable_reason=$teardown.unavailable_reason;read_bytes=$teardown.read_bytes
                    command=$teardown.command_hex;msi=$teardown.msi
                    msi_enable_at_release=$enableAtRelease;msi_enable_expected_at_release=$enableExpected
                    msi_enable_at_handoff=$enableAtHandoff;msi_address_data_match_handoff=$addressDataMatch
                    owner_resets=$teardown.owner_resets;owner_reset_failures=$teardown.owner_reset_failures
                    nvidia_start_verified=$false;failure_cause_proven=$false}
                Write-Host "PCI teardown: available=$($teardown.image_available), paired=$paired, $($teardown.unavailable_reason); MSI Enable=$enableAtRelease (expected 0 at release), address/data match=$addressDataMatch. Diagnostic only."
            } else {$teardownStatus='failed';Write-Warning 'PCI teardown decoding failed; raw preserved.'}
        }
    }
    $coldEvidence = $null
    $coldDecodeStatus = 'absent'
    # Pair cold evidence with the selected UnlockRecord's device scope. If
    # no unlock record exists, retain the admission-only fallback lookup.
    $cold = Join-Path (Split-Path -Parent $raw) 'ColdRecord.bin'
    if (-not (Test-Path -LiteralPath $raw) -and -not (Test-Path -LiteralPath $cold) -and
        (Test-Path -LiteralPath (Join-Path $dir 'second-shape\ColdRecord.bin'))) {
        $cold = Join-Path $dir 'second-shape\ColdRecord.bin'
    }
    if (Test-Path -LiteralPath $cold) { $coldDecodeStatus = 'decoder_unavailable' }
    if ((Test-Path -LiteralPath $cold) -and $python -and (Test-Path -LiteralPath (Join-Path $bundle 'decode_cold_entry.py'))) {
        & $python.Source (Join-Path $bundle 'decode_cold_entry.py') $cold --json | Out-File (Join-Path $dir 'cold-decoded.json') -Encoding utf8
        if ($LASTEXITCODE -eq 0) {
            $coldEvidence=Get-Content (Join-Path $dir 'cold-decoded.json') -Raw | ConvertFrom-Json
            $admission=$coldEvidence.admission_ready
            $coldDecodeStatus='decoded'
        } else {
            $coldDecodeStatus='failed'
            Write-Warning 'Raw cold record preserved; decoding failed. No admission or engine outcome inferred.'
        }
    }
    $mode = Get-OptionalRegistryValue -LiteralPath $serviceKey -Name 'Mode'
    $boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
    if($null -ne $teardownSummary) {
        $teardownSummary.collection_boot_matches=([Math]::Abs(([DateTimeOffset]::Parse($boot)-[DateTimeOffset]::Parse($teardown.boot_utc)).TotalSeconds) -lt 2)
    }
    $differentBoot = $false; $sameArm = $false; $since = [DateTimeOffset]::Parse($boot).UtcDateTime
    $collectionArmFile=$armFile
    $autoEnabled=Get-OptionalRegistryValue $serviceKey 'AutoBootEnabled'
    $autoState=$null
    $autoRaw=Get-OptionalRegistryValue $serviceKey 'AutoBootState'
    if($null -ne $autoRaw){try{
        $parsedAuto=([string]$autoRaw)|ConvertFrom-Json
        if($parsedAuto.schema -notin @(1,2) -or $parsedAuto.driver_version -ne $driverVersion -or $parsedAuto.phase -notin @('pending','disabled') -or $parsedAuto.pending_attempt_id -notmatch '^[0-9a-f]{16}$'){throw 'Invalid automatic policy state'}
        if($parsedAuto.armed_in_boot_utc -is [datetime]){
            if($parsedAuto.armed_in_boot_utc.Kind -eq [DateTimeKind]::Unspecified){throw 'Arming boot timestamp has no zone'}
        }else{[void][datetimeoffset]::Parse($parsedAuto.armed_in_boot_utc,[Globalization.CultureInfo]::InvariantCulture)}
        if($parsedAuto.schema -eq 2){
            . (Join-Path $bundle 'BootRetry.ps1')
            [byte[]]$journalBytes=Get-OptionalRegistryValue $serviceKey BootRetryJournal
            if($null -ne $journalBytes){[IO.File]::WriteAllBytes((Join-Path $dir 'BootRetryJournal.bin'),$journalBytes)}
            $parsedAuto=Add-RetryState $parsedAuto
        }
        $autoState=$parsedAuto
    }catch{$autoState=$null;Write-Warning 'Automatic policy state is unreadable; no renewal inferred.'}}
    if($record -and $record.policy -eq 2){
        $ticketPath=Join-Path ([Environment]::GetFolderPath('CommonApplicationData')) ('GpuUnlock-0.10.8\data\ticket-'+$record.attempt_id+'.json')
        if(Test-Path -LiteralPath $ticketPath){$collectionArmFile=$ticketPath}
    }
    if (Test-Path -LiteralPath $collectionArmFile) {
        $arm = ([IO.File]::ReadAllText($collectionArmFile)) | ConvertFrom-Json
        $differentBoot = $boot -ne $arm.armed_in_boot_utc
        $since = [DateTimeOffset]::Parse($arm.armed_utc).UtcDateTime
        if ($record) { $sameArm = $record.attempt_id -eq $arm.attempt_id }
    }
    if($null -ne $autoState -and $autoState.schema -eq 2){
        $differentBoot=$boot -ne $autoState.armed_in_boot_utc
        $sameArm=$null -ne $record -and $record.attempt_id -ceq $autoState.pending_attempt_id
        $since=if($autoState.armed_utc -is [datetime]){$autoState.armed_utc.ToUniversalTime()}else{[DateTimeOffset]::Parse($autoState.armed_utc,[Globalization.CultureInfo]::InvariantCulture).UtcDateTime}
    }
    Save-BootDiagnostics $dir $since
    $imageEvidence=[ordered]@{ path=$null; sha256=$null; matches_bundle=$false; error=$null }
    try {
        $currentService=Get-CimInstance Win32_SystemDriver -Filter "Name='GpuUnlockPnp'"
        $currentImage=([string]$currentService.PathName).Trim('"') -replace '^\\SystemRoot', $env:windir
        $currentImage=$currentImage -replace '^\\\?\?\\',''
        $imageEvidence.path=$currentImage; $imageEvidence.sha256=Get-Sha $currentImage
        $imageEvidence.matches_bundle=$imageEvidence.sha256 -eq (Get-Sha (Join-Path $bundle 'package\gpuunlock_pnp.sys'))
    } catch { $imageEvidence.error=$_.Exception.Message }
    $imageEvidence | ConvertTo-Json | Set-Content (Join-Path $dir 'service-image.json') -Encoding utf8
    # The token's marker file: kept as it is, and compared with the arm.
    Save-Marker $dir
    $markerText = Get-MarkerText
    $markerMatchesArm = $false
    if ($null -ne $markerText -and (Test-Path -LiteralPath $armFile)) {
        $armForMarker = Get-Content $armFile -Raw | ConvertFrom-Json
        # The driver writes "gpuunlock consumed <attempt><arm>" in hex.
        $markerMatchesArm = $markerText -match ('^gpuunlock consumed ' + [regex]::Escape([string]$armForMarker.attempt_id) + '[0-9a-f]{16}$')
    }
    $summary = $null
    if ($record) {
        $summary = [ordered]@{ stage=$record.stage_name; state=$record.attempt_state; attempt_id=$record.attempt_id; matches_arm=$sameArm
            armed_utc=$record.armed_utc; arm_age_seconds_at_load=$record.arm_age_seconds; policy=$record.policy_name
            mode_written=$record.mode_written; token_durable=$record.token_durable; token_consumed=$record.token_consumed
            consume_status=$record.consume_status_hex; readback=$record.readback; refusal=$record.refusal_name; replay_refused=$record.replay_refused
            undurable_accepted=$record.undurable_accepted
            hive_flush=$record.flush_status_hex; marker_status=$record.marker_status_hex; later_flush=$record.later_flush_status_hex
            snapshot_status=$record.snapshot_status_hex; snapshot_bytes=('0x{0:x}' -f $record.snapshot_bytes)
            engine_errno=$record.engine_errno; engine_seconds=$record.engine_seconds; engine_reported_success=$record.engine_reported_success
            ss0_after=$record.ss0_after_hex; ss1_after=$record.ss1_after_hex; selectors_show_unlock=$record.selectors_show_unlock
            resets=$record.resets; reset_failures=$record.reset_failures; exposed=$record.exposed; cancelled=$record.cancelled; aborted=$record.aborted
            command_original=$record.command_original_hex; command_final=$record.command_final_hex
            observations=$record.observations; failed_observations=$record.failed_observations; final_differences=$record.final_differences
            header_differences=$record.header_differences; capability_differences=$record.capability_differences; vendor_differences=$record.vendor_differences
            unknown_differences=$record.unknown_differences
            configuration_unchanged=$record.configuration_unchanged; differences=$record.differences }
        $recordProvenance=if($sameArm){'matches recorded ticket; verify current boot proof'}else{'HISTORICAL OR UNPAIRED: no current-ticket success inferred'}
        $summary['record_provenance']=$recordProvenance
        Write-Host "Attempt record ($recordShape; $recordProvenance): $($record.stage_name); $($record.attempt_state)"
        Write-Host "Token: Mode=0 written=$($record.mode_written), durable=$($record.token_durable) (hive $($record.flush_status_hex), marker $($record.marker_status_hex)); arm match=$sameArm"
        if ($null -ne $record.configuration_unchanged) {
            Write-Host "Final configuration unchanged: $([string]$record.configuration_unchanged); $($record.final_differences) dwords differ ($($record.header_differences) header, $($record.capability_differences) capability, $($record.vendor_differences) vendor, $($record.unknown_differences) unknown). MSI replay is described by the separate paired handoff record."
        }
    } else { Write-Host "No decodable attempt record ($recordShape)." }
    # What the driver's requests for DMA memory returned, from the full engine
    # log tail, from the same scope as the selected UnlockRecord. The driver
    # emits all calls, but a bounded saved log is not the complete history.
    # The file is read with the plain file API: lines from Get-Content carry
    # provider notes that the JSON writer would follow into the provider.
    $bufferRequests = $null
    $bufferTotals = $null
    $bufferLogShape = 'absent'
    $logPath = Join-Path (Split-Path -Parent $raw) 'engine-log.txt'
    if (-not (Test-Path -LiteralPath $raw) -and -not (Test-Path -LiteralPath $logPath) -and
        (Test-Path -LiteralPath (Join-Path $dir 'second-shape\engine-log.txt'))) {
        $logPath = Join-Path $dir 'second-shape\engine-log.txt'
    }
    if (Test-Path -LiteralPath $logPath -PathType Leaf) {
        $bufferLogShape = if ($logPath -like '*second-shape*') { 'doubled Device Parameters' } else { 'Device Parameters' }
        $logText = [IO.File]::ReadAllText($logPath)
        $lines = @($logText -split '\r?\n' |
            Where-Object { $_ -match 'common buffer|: refused 0x|: answered 0x' } | ForEach-Object { ([string]$_).Trim() })
        if ($lines.Count) { $bufferRequests = $lines }
        $traceMatch = [regex]::Match($logText,'(?m)^common buffer trace: allocations=(\d+) requests=(\d+) scope=bounded_tail;')
        if ($traceMatch.Success) { $bufferTotals = [ordered]@{ allocations=[uint64]$traceMatch.Groups[1].Value; requests=[uint64]$traceMatch.Groups[2].Value } }
    }
    if ($null -ne $bufferRequests) {
        Write-Host "DMA memory requests (bounded engine-log tail; first-allocation replays are samples):"
        $bufferRequests | ForEach-Object { Write-Host "  $_" }
    }
    $stillArmed = ($null -ne $mode -and [uint32]$mode -eq 4)
    [ordered]@{ collected_utc=(Get-Date).ToUniversalTime().ToString('o'); boot_utc=$boot; different_boot_since_arm=$differentBoot
        operator_boot_provenance=$BootProvenance; provenance_is_operator_statement=$true; operator_display_status=$DisplayStatus
        service_image=$imageEvidence; mode=$mode; mode_still_armed=$stillArmed
        auto_boot_enabled=$autoEnabled; auto_boot_state=$autoState
        marker_file=$markerFile; marker_present=($null -ne $markerText); marker_text=$markerText; marker_matches_arm=$markerMatchesArm
        attempt_record_shape=$recordShape; attempt=$summary; latest_cold_record_admission_ready=$admission
        pci_handoff_decode_status=$handoffStatus; pci_handoff=$handoffSummary
        pci_teardown_decode_status=$teardownStatus; pci_teardown=$teardownSummary
        cold_record_decode_status=$coldDecodeStatus; common_buffer_requests=$bufferRequests
        common_buffer_log_shape=$bufferLogShape; common_buffer_requests_scope='bounded_engine_log_tail'
        common_buffer_history_complete=$false; common_buffer_trace_totals=$bufferTotals
        latest_cold_record=$(if ($coldEvidence) { [ordered]@{ scope=$coldEvidence.record_scope; entry_ready=$coldEvidence.cold_entry_ready
            engine_hook_called=$coldEvidence.engine_hook_called; admission_only_ready=$coldEvidence.admission_ready } } else { $null })
        nvidia_status=[string]$device.Status; problem_code=$problem; problem_status=$problemStatus; nvidia_smi_exit_code=$smiCode
        automated_verdict='Requires review of the attempt record, signed image and stack, boot provenance, display status and a rate measurement. Nothing here alone is a success claim.'
    } | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $dir 'collection.json') -Encoding utf8
    Write-Host "Saved $dir; NVIDIA $($device.Status), problem $problem; Mode=$mode; marker present=$($null -ne $markerText)."
    $futureAutomaticTicket=$stillArmed -and $autoEnabled -eq 1 -and $null -ne $autoState -and $autoState.phase -eq 'pending' -and $autoState.armed_in_boot_utc -eq $boot
    if($futureAutomaticTicket){Write-Host 'Mode=4 is an enrolled next-full-boot ticket. BootStatus shows its identity; Disarm or DisableBoot cancels future renewal.'}
    if ($stillArmed -and -not $futureAutomaticTicket) { Write-Warning 'Mode is still 4: this load did not spend the token (no Fill reached, or the arm had expired). Disarm now unless a fresh arm and one more restart are intended.' }
    Write-Host 'Collect never arms. The record shows what the driver saw; the rate cap being gone is a separate measurement.'
}
