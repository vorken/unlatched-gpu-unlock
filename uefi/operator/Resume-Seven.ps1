# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
[CmdletBinding()]
param([ValidateSet('Inspect','Resume')][string]$Action='Inspect')
$ErrorActionPreference='Stop'
throw 'R3 is an existing-seven-attempt route fix only. Use the reviewed Fix-Route wrapper.'
. (Join-Path $PSScriptRoot 'Common.ps1')
. (Join-Path $PSScriptRoot 'Resume.ps1')
Initialize-Ua
if($Action -eq 'Resume'){$result=Invoke-UaResumeSeven}else{
 Assert-UaAdmin
 $partial=Get-UaPartialState;$fw=New-UaFirmware
 try{Assert-UaUnenrolled $fw $partial.request}finally{$fw.Dispose()}
 $result=[ordered]@{result='PASS_PARTIAL_INSTALL_READ_ONLY_SEVEN_RESUME_READY';session=$partial.request.session;proposed_max_attempts=7;firmware_task_acl_or_payload_writes=$false}
}
ConvertTo-Json -InputObject $result -Depth 20
