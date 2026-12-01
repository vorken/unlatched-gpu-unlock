# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
[CmdletBinding()]
param([ValidateSet('Inspect','Install')][string]$Action='Inspect')
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'Common.ps1')
Initialize-Ua
if($Action -eq 'Install'){throw 'R3 is an existing-R2 route fix only. Use the reviewed Fix-Route wrapper; no new journal installation.'}else{$result=[ordered]@{result='INSPECT_ONLY_NO_CHANGES';identity=(Get-UaIdentity);windows=(Get-UaReadiness);firmware_deployment_status='not_queried_by_inspect'}}
ConvertTo-Json -InputObject $result -Depth 20
