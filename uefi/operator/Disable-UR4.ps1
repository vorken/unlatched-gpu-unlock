# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'Common.ps1')
. (Join-Path $PSScriptRoot 'BootMonitor.ps1')
Initialize-Ua
ConvertTo-Json -InputObject (Invoke-UaDisable) -Depth 20
