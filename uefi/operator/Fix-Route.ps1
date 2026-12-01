# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
[CmdletBinding()]
param([ValidateSet('Inspect','Apply')][string]$Action='Inspect')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'Common.ps1')
. (Join-Path $PSScriptRoot 'Resume.ps1')
. (Join-Path $PSScriptRoot 'RouteFix.ps1')
Initialize-Ua
if($Action -eq 'Apply'){$result=Invoke-UaRouteFix}else{
 Assert-UaAdmin;$prepared=Get-UaR2Prepared;$fw=New-UaFirmware
 try{$order=Convert-UaVariable ($fw.Read('BootOrder',[Ur4R3.Protocol]::Global));Assert-UaRouteUnspent $fw $prepared.request $order}finally{$fw.Dispose()}
 $result=[ordered]@{result='INSPECT_R3_ROUTE_ONLY';session=$prepared.request.session;journal_or_settings_changed=$false}
}
$result | ConvertTo-Json -Depth 20
