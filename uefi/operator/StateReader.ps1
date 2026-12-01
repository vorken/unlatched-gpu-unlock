# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$script:Ur3Gpu='PUBLIC_REFERENCE_GPU_INSTANCE_NOT_ENROLLED'
$script:Ur3InfHash='3308aa6091f73979f2fab40787dbfaf2172382ecffd279554e304dd790edf0f2'
function Get-Ur3Sha([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
function Assert-Ur3Administrator {
    $p=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
    if(-not $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Run this phase in Administrator PowerShell.'}
}
function Read-Ur3Registry([string]$Path) {
    $key=[Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($Path,$false)
    if($null -eq $key){return $null}
    try {
        $values=[ordered]@{}
        foreach($name in $key.GetValueNames()) {
            $value=$key.GetValue($name,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            if($value -is [byte[]]){$value=[Convert]::ToBase64String($value)}
            $values[$name]=[ordered]@{kind=$key.GetValueKind($name).ToString();value=$value}
        }
        return $values
    } finally {$key.Dispose()}
}
function Get-Ur3Ci {
    if(-not ('Ur3CiQuery' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Ur3CiQuery {
 [StructLayout(LayoutKind.Sequential)] public struct CI { public uint Length; public uint Options; }
 [DllImport("ntdll.dll")] public static extern int NtQuerySystemInformation(uint c, ref CI info, uint size, out uint returned);
 public static uint Read() {
  CI info=new CI(); info.Length=8; uint returned;
  int status=NtQuerySystemInformation(103,ref info,8,out returned);
  if(status!=0 || returned!=8) throw new InvalidOperationException("Code-integrity query failed: "+status);
  return info.Options;
 }
}
'@
    }
    $options=[Ur3CiQuery]::Read()
    [ordered]@{options=$options; options_hex=('0x{0:x8}' -f $options);test_signing_effective=(($options -band 2) -ne 0)}
}
function Read-Ur3PnpValue($Property,[string]$Name) {
    if($null -eq $Property){throw "PnP property is missing: $Name"}
    if($Name -in @('LowerFilters','UpperFilters') -and [string]$Property.Type -eq 'Empty'){return $null}
    if($null -eq $Property.PSObject.Properties['Data']){throw "PnP property has no data: $Name"}
    return $Property.Data
}
function Get-Ur3State {
    $gpu=Get-PnpDevice -InstanceId $script:Ur3Gpu -ErrorAction Stop
    $properties=[ordered]@{}
    foreach($name in @('Service','DriverInfPath','Stack','LowerFilters','UpperFilters','ProblemCode')) {
        $p=Get-PnpDeviceProperty -InstanceId $script:Ur3Gpu -KeyName ('DEVPKEY_Device_'+$name) -ErrorAction Stop
        $properties[$name]=Read-Ur3PnpValue $p $name
    }
    $drivers=@(Get-CimInstance Win32_SystemDriver | Where-Object Name -Match '(?i)gpu.?unlock' |
        Select-Object Name,State,Started,StartMode,PathName)
    $tasks=@(Get-ScheduledTask | Where-Object TaskName -Match '(?i)^GpuUnlock' | Select-Object TaskPath,TaskName,State)
    $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
    [ordered]@{
        utc=[DateTime]::UtcNow.ToString('o')
        boot_utc=(Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
        elevated=([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
        gpu_status=[string]$gpu.Status;gpu_instance=$script:Ur3Gpu;properties=$properties
        drivers=$drivers;unlock_tasks=$tasks
        parameters=(Read-Ur3Registry 'SYSTEM\CurrentControlSet\Services\GpuUnlockPnp\Parameters')
        service=(Read-Ur3Registry 'SYSTEM\CurrentControlSet\Services\GpuUnlockPnp')
        display_class=(Read-Ur3Registry 'SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}')
        secure_boot=(Read-Ur3Registry 'SYSTEM\CurrentControlSet\Control\SecureBoot\State')
        code_integrity=(Get-Ur3Ci)
        exact_inf_present=(Test-Path -LiteralPath "$env:windir\INF\oem148.inf")
    }
}
function Assert-Ur3Inert($State) {
    if($State.gpu_status -ne 'OK' -or $State.properties.ProblemCode -ne 0 -or $State.properties.Service -ne 'nvlddmkm') {throw 'NVIDIA is not healthy on its expected base driver.'}
    if(@($State.properties.Stack).Count -lt 2){throw 'Device stack is missing.'}
    foreach($item in @($State.properties.Stack)+@($State.properties.LowerFilters)+@($State.properties.UpperFilters)) {
        if([string]$item -match '(?i)gpu.?unlock'){throw 'An unlock filter remains attached.'}
    }
    foreach($driver in $State.drivers){if($driver.Started -or $driver.State -eq 'Running'){throw 'An unlock driver is running.'}}
    foreach($task in $State.unlock_tasks){if([string]$task.State -ne 'Disabled'){throw "Unlock task is not disabled: $($task.TaskName)"}}
    if($null -eq $State.parameters -and $State.exact_inf_present){throw 'Installed unlock package has no readable arming state.'}
    if($null -ne $State.parameters) {
        foreach($name in @('Mode','AutoBootEnabled')) {
            if(-not $State.parameters.Contains($name) -or $State.parameters[$name].value -ne 0){throw "$name is not explicitly zero."}
        }
    }
    if($null -ne $State.display_class) {
        foreach($name in @('LowerFilters','UpperFilters')) {
            if($State.display_class.Contains($name) -and [string]::Join(';',@($State.display_class[$name].value)) -match '(?i)gpu.?unlock'){throw 'Display class has an unlock filter.'}
        }
    }
}
function Assert-Ur3Retired($State) {
    Assert-Ur3Inert $State
    if($State.exact_inf_present){throw 'oem148.inf is still present; stop before changing signing.'}
    $matching=@(Get-WindowsDriver -Online | Where-Object {
        $_.Driver -eq 'oem148.inf' -or
        (([IO.Path]::GetFileName($_.OriginalFileName) -eq 'gpuunlock_pnp.inf') -and
        (Test-Path -LiteralPath $_.OriginalFileName) -and (Get-Ur3Sha $_.OriginalFileName) -eq $script:Ur3InfHash)
    })
    if($matching.Count -ne 0){throw 'The exact r5 unlock package remains in DriverStore.'}
}
function New-Ur3Receipt([string]$Phase) {
    $path=Join-Path $PSScriptRoot ('receipts\'+$Phase+'-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff'))
    New-Item -ItemType Directory -Path $path -ErrorAction Stop | Out-Null
    return $path
}
function Save-Ur3Json([string]$Path,$Value) {
    if(Test-Path -LiteralPath $Path){throw "Receipt already exists: $Path"}
    $Value|ConvertTo-Json -Depth 18|Set-Content -LiteralPath $Path -Encoding UTF8
}
