# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# File-only power guard and recovery tests. Every machine boundary is mocked.
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$root=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$validation=if($env:UNLATCHED_VALIDATION_DIR){$env:UNLATCHED_VALIDATION_DIR}else{Join-Path $root 'build\validation'}
$gpu='PCI\VEN_10DE&DEV_249C&SUBSYS_11141D05&REV_A1\MODEL_ONLY';$thumb='1'*40
. (Join-Path $root 'windows\boot_policy.ps1')
$model=Join-Path $validation ('recovery-model-'+[guid]::NewGuid().ToString('N'))
$bootInstallRoot=Join-Path $model 'GpuUnlock-0.10.8';$bootPayload=Join-Path $bootInstallRoot 'payload';$bootData=Join-Path $bootInstallRoot 'data'
[IO.Directory]::CreateDirectory($bootData)|Out-Null
$bundle=$bootPayload;$RunDirectory=$bootData;$serviceKey='Registry::MODEL';$publishedFile=Join-Path $model 'published-inf.txt'
[IO.File]::WriteAllText($publishedFile,'oem900.inf')
$startup=[IO.File]::ReadAllBytes((Join-Path $validation 'host\startup-auto.bin'))
$script:checks=0;$script:events=[Collections.Generic.List[string]]::new()
function Check([bool]$Condition,[string]$Name){if(-not $Condition){throw "FAIL: $Name"};$script:checks++;Write-Host "PASS: $Name"}
function Denied([scriptblock]$Operation,[string]$Name){$failed=$false;try{&$Operation|Out-Null}catch{$failed=$true};Check $failed $Name}
function Get-ItemPropertyValue {param($LiteralPath,$Name,$ErrorAction)
    if(-not $script:power.ContainsKey($Name)){throw 'MODEL_UNKNOWN_POWER_SETTING'}
    return $script:power[$Name]
}
function Test-Path {param($LiteralPath,$ErrorAction)
    if($LiteralPath -like '*hiberfil.sys'){if($script:powerFileError){throw 'MODEL_FILE_QUERY_ERROR'};return $script:hiberfile}
    if($LiteralPath -like '*inert-install.json'){return $true}
    throw "UNEXPECTED_PATH_QUERY: $LiteralPath"
}
$script:power=@{HiberbootEnabled=0;HibernateEnabled=1};$script:hiberfile=$true;$script:powerFileError=$false
Assert-FullBootPolicy;Check $true 'explicitly disabled Fast Startup is accepted'
$script:power=@{HiberbootEnabled=1;HibernateEnabled=0};$script:hiberfile=$false
Assert-FullBootPolicy;Check $true 'saved Fast Startup preference with disabled hibernation and absent hiberfile is accepted'
$script:hiberfile=$true
Denied {Assert-FullBootPolicy} 'a hiberfile with saved Fast Startup preference is refused'
$script:hiberfile=$false;$script:power.HibernateEnabled=1
Denied {Assert-FullBootPolicy} 'enabled hibernation with saved Fast Startup preference is refused'
$script:power.HibernateEnabled=0;$script:powerFileError=$true
Denied {Assert-FullBootPolicy} 'unknown hiberfile availability fails closed'
$script:powerFileError=$false;$script:power.HiberbootEnabled=2
Denied {Assert-FullBootPolicy} 'unknown Fast Startup preference fails closed'
$script:power.HiberbootEnabled='0'
Denied {Assert-FullBootPolicy} 'wrong registry value type fails closed'
$script:power.HiberbootEnabled=1;$script:power.Remove('HibernateEnabled')
Denied {Assert-FullBootPolicy} 'missing hibernation setting fails closed'

function Get-Dword([string]$Name){return [uint32]$script:values[$Name]}
function Set-Dword([string]$Name,[uint32]$Value){
    $script:events.Add("set:$Name=$Value");if($script:failAt -eq $Name){throw 'MODEL_WRITE_FAILURE'}
    $script:values[$Name]=$Value
}
function Flush-ServiceKey {$script:events.Add('flush');if($script:failAt -eq 'flush'){throw 'MODEL_FLUSH_FAILURE'}}
function Set-Mode([int]$Mode){Set-Dword Mode $Mode;Flush-ServiceKey}
function Invoke-BootLocked([scriptblock]$Operation){&$Operation}
function Get-ScheduledTask {param($TaskName,$ErrorAction)
    if($TaskName -eq 'GpuUnlock-0.10.8-ReplenishBudget'){return $null}
    if(-not $script:taskExists){return $null}
    $arguments=Get-BootTaskArguments
    if($script:wrongTask){$arguments+=' -Unexpected'}
    return [pscustomobject]@{TaskName=$bootTaskName;TaskPath='\';Principal=[pscustomobject]@{UserId='SYSTEM'};
        Actions=@([pscustomobject]@{Execute=(Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe');Arguments=$arguments})}
}
function Disable-ScheduledTask {param($TaskName);$script:events.Add('task-disable')}
function Stop-ScheduledTask {param($TaskName,$ErrorAction);$script:events.Add('task-stop');if($script:failAt -eq 'stop'){throw 'MODEL_STOP_FAILURE'}}
function Unregister-ScheduledTask {param($TaskName,[switch]$Confirm);$script:events.Add('task-unregister');if($script:failAt -eq 'unregister'){throw 'MODEL_UNREGISTER_FAILURE'};$script:taskExists=$false}
function Move-BootInstallation($Task){$script:events.Add('archive');if($script:failAt -eq 'archive'){throw 'MODEL_ARCHIVE_FAILURE'};$script:retained=$false;return 'model-archive'}
function Reset-Model {
    $script:values=@{AutoBootEnabled=1;Mode=4};$script:events.Clear();$script:failAt=''
    $script:taskExists=$true;$script:retained=$true;$script:wrongTask=$false
}
Reset-Model
Reset-BootEnrollment
Check ($script:values.AutoBootEnabled -eq 0 -and $script:values.Mode -eq 0) 'explicit reset leaves both native gates inert'
Check ($script:events[0] -eq 'set:AutoBootEnabled=0' -and $script:events[1] -eq 'flush' -and $script:events[2] -eq 'set:Mode=0') 'reset durably disables enrollment before task or archive operations'
Check ($script:events.IndexOf('task-stop') -lt $script:events.IndexOf('archive') -and $script:events.IndexOf('archive') -lt $script:events.IndexOf('task-unregister')) 'reset stops the exact task, archives evidence, then unregisters it'
Check (-not $script:taskExists -and -not $script:retained) 'successful reset clears the installation-name collision without deleting evidence'
foreach($failure in @('Mode','stop','archive','unregister')){
    Reset-Model;$script:failAt=$failure
    Denied {Reset-BootEnrollment} "reset reports failure at $failure"
    Check ($script:values.AutoBootEnabled -eq 0) "reset failure at $failure keeps native automatic gate disabled"
}
Reset-Model;$script:wrongTask=$true
Denied {Reset-BootEnrollment} 'same-name task with foreign action is not removed'
Check ($script:values.AutoBootEnabled -eq 0 -and -not($script:events -contains 'task-stop') -and -not($script:events -contains 'archive')) 'foreign task refusal retains evidence after disabling the native gate'
Reset-Model;$script:failAt='AutoBootEnabled'
Denied {Reset-BootEnrollment} 'failed native disable is reported before cleanup'
Check (-not($script:events -contains 'archive') -and -not($script:events -contains 'task-unregister')) 'failed native disable never proceeds to cleanup'

# Re-enrollment uses the real EnableBoot and ticket writer over file-only mocks.
function Assert-FullBootPolicy {}
function Assert-BootInstalledImage {return 'oem900.inf'}
function Get-BootUptimeMs {return [uint64]200000}
function Get-BootUtc {return [datetime]'2026-11-27T00:00:00Z'}
function Get-Sha([string]$Path){return ('a'*64)}
function Get-OptionalRegistryValue([string]$Path,[string]$Name){if($Name -eq 'StartupLatest'){return ,$startup};if($script:values.ContainsKey($Name)){return $script:values[$Name]};return $null}
function New-ItemProperty {param($LiteralPath,$Name,$PropertyType,$Value,[switch]$Force)
    if($LiteralPath -ne 'Registry::MODEL' -or $PropertyType -notin @('String','Binary')){throw 'REAL REGISTRY WRITE FORBIDDEN'}
    $script:values[$Name]=$Value
}
function Initialize-Marker([string]$Id,[string]$Arm){$script:events.Add('marker');return @{flushed_to_disk=$true}}
function New-BootInstallation {if($script:retained -or $script:taskExists){throw 'MODEL_NAME_COLLISION'};$script:retained=$true}
function Register-BootMonitor {$script:taskExists=$true;$script:events.Add('task-register')}
function Register-ScheduledTask {throw 'REAL TASK REGISTRATION FORBIDDEN IN OFFLINE MODEL'}
function Register-ReplenishTask {$script:events.Add('manual-task-register')}
Reset-Model;Reset-BootEnrollment;Enable-BootPolicy
Check ($script:values.AutoBootEnabled -eq 1 -and $script:values.Mode -eq 4 -and $script:taskExists) 'explicit reset permits a fresh verified re-enrollment'
Check ($script:events.IndexOf('task-register') -lt $script:events.LastIndexOf('set:Mode=4')) 'fresh monitor registration precedes final ticket activation'

$secure=[Security.AccessControl.DirectorySecurity]::new();$secure.SetSecurityDescriptorSddlForm('O:BAG:BAD:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)')
Check (Test-BootEvidenceAcl $secure) 'safe inherited SYSTEM and Administrators evidence ACL is accepted'
$secure.SetSecurityDescriptorSddlForm('O:BAG:BAD:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;BU)')
Check (-not(Test-BootEvidenceAcl $secure)) 'user-writable evidence is refused for archival'
Write-Host "Boot recovery/power model: $script:checks checks passed; no registry, task, device or power-setting access."
