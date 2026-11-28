# Modified for Unlatched, 2026-11-28: r5 reviewfix1 source preparation; original notices retained.
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) 2026 Unlatched contributors
# Added 2026-11-27. Preview only: creates task XML; never registers a task.
[CmdletBinding()]
param([string]$ViewerPath,[string]$OutputDirectory)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function New-StatusTaskXml([string]$UserSid,[string]$Exe,[string]$Viewer){
    if($UserSid -notmatch '^S-1-5-21-(\d+-){3}\d+$'){throw 'Expected the interactive user SID'}
    if(-not [IO.Path]::IsPathRooted($Viewer) -or $Viewer.Contains('"')){throw 'Viewer path must be absolute and contain no quote'}
    $esc=[Security.SecurityElement]
    $argsText='-NoProfile -ExecutionPolicy Bypass -WindowStyle Normal -File "'+$Viewer+'" -Window'
    return ('<?xml version="1.0" encoding="UTF-16"?>'+
        '<Task version="1.3" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">'+
        '<RegistrationInfo><Description>Read-only Unlatched boot status, three minutes after user login.</Description></RegistrationInfo>'+
        '<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>'+$esc::Escape($UserSid)+'</UserId><Delay>PT3M</Delay></LogonTrigger></Triggers>'+
        '<Principals><Principal id="User"><UserId>'+$esc::Escape($UserSid)+'</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>'+
        '<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><ExecutionTimeLimit>PT30M</ExecutionTimeLimit><Enabled>true</Enabled></Settings>'+
        '<Actions Context="User"><Exec><Command>'+$esc::Escape($Exe)+'</Command><Arguments>'+$esc::Escape($argsText)+'</Arguments></Exec></Actions></Task>')
}
if(-not $ViewerPath){$ViewerPath=Join-Path $PSScriptRoot 'Show-UnlockStatus.ps1'}
$ViewerPath=[IO.Path]::GetFullPath($ViewerPath)
if(-not(Test-Path -LiteralPath $ViewerPath -PathType Leaf)){throw 'Pass the packaged Show-UnlockStatus.ps1 path'}
if(-not $OutputDirectory){$OutputDirectory=Join-Path $env:LOCALAPPDATA ('Unlatched\Task-Preview\'+[guid]::NewGuid().ToString('N'))}
if(Test-Path -LiteralPath $OutputDirectory){throw 'Preserve the existing task preview; choose a new output directory'}
$sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$xml=New-StatusTaskXml $sid (Join-Path $env:windir 'System32\WindowsPowerShell\v1.0\powershell.exe') $ViewerPath
[IO.Directory]::CreateDirectory($OutputDirectory)|Out-Null
$path=Join-Path $OutputDirectory 'Unlatched-Status.xml'
[IO.File]::WriteAllText($path,$xml,[Text.UnicodeEncoding]::new($false,$true))
Write-Host ('Prepared preview: '+$path)
Write-Host 'No task was registered. Review XML before an explicit user-session registration.'
