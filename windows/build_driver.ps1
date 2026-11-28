# SPDX-License-Identifier: GPL-2.0-only
# Build the selected boot-time/diagnostic KMDF component with MSVC and the WDK.
# Modified for Unlatched, 2026-11-27: remove the retired helper build path; keep spaced native arguments quote-safe.
param([string]$WdkRoot, [switch]$MappingLibrary, [switch]$PnpDriver, [switch]$UnlockAttempt,
	[switch]$ObserverDriver, [switch]$ReadinessDriver, [switch]$MseDriver, [switch]$ResetProbeDriver, [switch]$Analyze, [string]$OutputDirectory)
$ErrorActionPreference = "Stop"
if (([int]$MappingLibrary.IsPresent + [int]$PnpDriver.IsPresent + [int]$UnlockAttempt.IsPresent + [int]$ObserverDriver.IsPresent + [int]$ReadinessDriver.IsPresent + [int]$MseDriver.IsPresent + [int]$ResetProbeDriver.IsPresent) -gt 1) {
	throw 'Choose one of MappingLibrary, PnpDriver, UnlockAttempt, ObserverDriver, ReadinessDriver, MseDriver or ResetProbeDriver'
}

if (-not ($MappingLibrary -or $PnpDriver -or $UnlockAttempt -or $ObserverDriver -or $ReadinessDriver -or $MseDriver -or $ResetProbeDriver)) {
    throw 'Select -UnlockAttempt or an explicit offline diagnostic/library target; the retired helper has been removed.'
}

$root = Split-Path -Parent $PSScriptRoot
$build = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) }
	elseif ($UnlockAttempt) { Join-Path $root 'build\offline-unlock-attempt' }
	elseif ($ObserverDriver) { Join-Path $root 'build\offline-observer' }
	elseif ($ReadinessDriver) { Join-Path $root 'build\offline-readiness' }
	elseif ($MseDriver) { Join-Path $root 'build\offline-mse' }
	elseif ($ResetProbeDriver) { Join-Path $root 'build\offline-reset-probe' }
	else { Join-Path $root 'build\offline' }
$obj = Join-Path $build "drvobj"
New-Item -ItemType Directory -Force -Path $build, $obj | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
	$vswhere = Join-Path $env:ProgramFiles "Microsoft Visual Studio\Installer\vswhere.exe"
}
if (-not (Test-Path $vswhere)) {
	throw "vswhere.exe not found; install Visual Studio Build Tools with the C/C++ workload"
}
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) {
	throw "no Visual Studio installation with the MSVC x64 toolset was found"
}
$msvc = $null
foreach ($tool in (Get-ChildItem (Join-Path $vs "VC\Tools\MSVC") | Sort-Object Name -Descending)) {
	$candidate = Join-Path $tool.FullName "bin\Hostx64\x64\cl.exe"
	if (Test-Path $candidate) {
		$msvc = $tool.FullName
		break
	}
}
if (-not $msvc) {
	throw "cl.exe was not found under $vs"
}

$kits = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10"
$wdk = if ($WdkRoot) { $WdkRoot } else { $kits }
$sdk = $null
foreach ($dir in (Get-ChildItem (Join-Path $wdk "Include") | Sort-Object Name -Descending)) {
	if (Test-Path (Join-Path $dir.FullName "km\ntddk.h")) {
		$sdk = $dir.Name
		break
	}
}
if (-not $sdk) {
	throw "WDK kernel headers were not found; install Microsoft.WindowsWDK"
}

$inc = Join-Path $wdk "Include\$sdk"
$sdkinc = Join-Path $kits "Include\$sdk"
$lib = Join-Path $wdk "Lib\$sdk\km\x64"
$env:INCLUDE = "$inc\km;$inc\km\crt;$sdkinc\shared;$sdkinc\ucrt;$msvc\include"
$env:LIB = "$msvc\lib\x64;$lib"
$env:PATH = "$msvc\bin\Hostx64\x64;$env:PATH"

$source = @()
$flags = @(
	"/nologo", "/c", "/std:c11", "/O2", "/W4", "/WX", "/GS-",
	"/D_KERNEL_MODE=1", "/D_AMD64_=1", "/D_WIN64", "/DUNICODE", "/D_UNICODE",
	"/I$(Join-Path $root 'windows\driver')",
	# Keep the builder's profile path out of object/debug records.
	# /pathmap is silently ignored without /experimental:deterministic.
	"/experimental:deterministic",
	"/pathmap:${root}\=C:/gpu-unlock-src/"
)
if ($MappingLibrary -or $PnpDriver -or $UnlockAttempt -or $ObserverDriver -or $ReadinessDriver -or $MseDriver -or $ResetProbeDriver) {
	$wdf = Join-Path $wdk 'Include\wdf\kmdf\1.35'
	if (-not (Test-Path (Join-Path $wdf 'wdf.h'))) { throw 'KMDF 1.35 headers missing' }
	$flags += "/I$wdf"
	$flags += '/DKMDF_VERSION_MAJOR=1', '/DKMDF_VERSION_MINOR=35'
	# Target Windows 11 (the reviewed laptop runs 26200). The engine's compat.h
	# is included by the provider, so its stdint/stdbool shims must come first.
	$flags = @("/I$(Join-Path $root 'windows\include_kernel')") + $flags
	$flags += '/D_WIN32_WINNT=0x0A00', '/DNTDDI_VERSION=0x0A00000F'
	# The provider includes the engine's headers, and every source that includes
	# compat.h must see the same branch of it as the engine does.
	if ($PnpDriver -or $UnlockAttempt -or $ObserverDriver -or $ReadinessDriver -or $MseDriver -or $ResetProbeDriver) {
		$flags += "/I$(Join-Path $root 'windows\include')", '/D__KERNEL__', '/DGU_KERNEL_BUILD'
	}
	$source = @((Join-Path $root 'windows\driver\pnp_dma.c'),
		(Join-Path $root 'windows\driver\dma_owner.c'),
		(Join-Path $root 'windows\driver\pnp_target.c'))
	if ($PnpDriver -or $UnlockAttempt) {
		$flags += '/Gy', '/Gw'
		$source += @((Join-Path $root 'windows\driver\pnp_driver.c'),
			(Join-Path $root 'windows\driver\pnp_txn.c'),
			(Join-Path $root 'windows\driver\pnp_cold.c'),
			(Join-Path $root 'windows\driver\pnp_hal.c'),
			(Join-Path $root 'windows\driver\pnp_pci_state.c'),
			(Join-Path $root 'windows\driver\pnp_handoff.c'),
			(Join-Path $root 'windows\driver\pnp_registry.c'),
			(Join-Path $root 'windows\driver\pnp_os_common.c'),
			(Join-Path $root 'windows\driver\pnp_os_kernel.c'))
	}
	if ($UnlockAttempt) {
		# The single unlock attempt. Only this image accepts Parameters\Mode=4 and
		# the owner's COLD_UNLOCK policy; every other image stays admission-only.
		$flags += '/DGU_UNLOCK_BUILD'
	}
	if ($ObserverDriver) {
		# Separate image: the owner, reset path, provider and engine are absent.
		# Function sections let the linker discard unused generic OS leaves,
		# including firmware file I/O and the MMIO write accessor.
		$flags += '/DGU_OBSERVER_ONLY', '/Gy', '/Gw'
		$source = @('observer_driver.c', 'pnp_observer.c', 'pnp_target.c',
			'pnp_registry.c', 'pnp_os_common.c', 'pnp_os_kernel.c') |
			ForEach-Object { Join-Path $root "windows\driver\$_" }
	}
	if ($ReadinessDriver) {
		$flags += '/DGU_READINESS_ONLY', '/Gy', '/Gw'
		$source = @('readiness_driver.c', 'pnp_readiness.c', 'pnp_target.c',
			'pnp_registry.c', 'pnp_os_common.c', 'pnp_os_kernel.c') |
			ForEach-Object { Join-Path $root "windows\driver\$_" }
		# Pure entry predicate only; no claim/reset/unlock engine.
		$source += Join-Path $root 'kernel\gpu_unlock\gfw_eval.c'
	}
	if ($MseDriver) {
		$flags += '/DGU_MSE_ONLY', '/Gy', '/Gw'
		$source = @('mse_driver.c', 'pnp_mse.c', 'pnp_target.c', 'pnp_registry.c',
			'pnp_os_common.c', 'pnp_os_kernel.c') |
			ForEach-Object { Join-Path $root "windows\driver\$_" }
		$source += Join-Path $root 'kernel\gpu_unlock\gfw_eval.c'
	}
	if ($ResetProbeDriver) {
		$flags += '/DGU_RESET_PROBE_ONLY', '/Gy', '/Gw'
		$source = @('reset_probe_driver.c', 'pnp_reset_probe.c', 'pnp_target.c', 'pnp_registry.c',
			'pnp_os_common.c', 'pnp_os_kernel.c') |
			ForEach-Object { Join-Path $root "windows\driver\$_" }
		$source += Join-Path $root 'kernel\gpu_unlock\gfw_eval.c'
	}

	if ($Analyze) {
		$flags += '/analyze', '/analyze:external-', '/external:W0'
		# System headers are external to this driver, as the WDK's own project
		# templates mark them: the analyzer does not report annotation notes
		# raised inside Microsoft's headers. Driver and engine code is analyzed.
		foreach ($external in @("$inc\km", "$inc\km\crt", "$sdkinc\shared", "$sdkinc\ucrt", "$msvc\include", $wdf)) {
			$flags += "/external:I$external"
		}
	}
	& (Join-Path $msvc 'bin\Hostx64\x64\cl.exe') @flags "/Fo$($obj.Replace('\','/'))/" @source
	if ($LASTEXITCODE -ne 0) { throw "cl.exe failed: $LASTEXITCODE" }
	if ($ObserverDriver -or $ReadinessDriver -or $MseDriver -or $ResetProbeDriver) {
		$wdfLib = Join-Path $wdk 'Lib\wdf\kmdf\x64\1.35'
		$imageName = if ($ResetProbeDriver) { 'gpuunlock_reset_probe' } elseif ($MseDriver) { 'gpuunlock_mse' } elseif ($ReadinessDriver) { 'gpuunlock_readiness' } else { 'gpuunlock_observer' }
		$out = Join-Path $build "$imageName.sys"
		$observerObjects = $source | ForEach-Object { Join-Path $obj (([IO.Path]::GetFileNameWithoutExtension($_)) + '.obj') }
		& (Join-Path $msvc 'bin\Hostx64\x64\link.exe') /nologo /DRIVER /SUBSYSTEM:NATIVE `
			/MACHINE:X64 /ENTRY:FxDriverEntry /OPT:REF /OPT:ICF /OUT:$out `
			"/MAP:$(Join-Path $build "$imageName.map")" @observerObjects `
			"$wdfLib\wdfdriverentry.lib" "$wdfLib\wdfldr.lib" ntoskrnl.lib hal.lib BufferOverflowK.lib
		if ($LASTEXITCODE -ne 0) { throw "link.exe (observer) failed: $LASTEXITCODE" }
		Copy-Item -LiteralPath (Join-Path $root "windows\driver\$imageName.inf") -Destination $build -Force
		Write-Host "built unsigned offline diagnostic $out; not signed, installed or loaded"
		return
	}
	if ($PnpDriver -or $UnlockAttempt) {
		# The unmodified kernel engine: same configuration as the driver sources.
		$engine = Join-Path $root 'kernel\gpu_unlock'
		$engineFlags = $flags + @(
			# Unmodified upstream engine: its reviewed, bounded narrowing
			# conversions (asset sizes, radix page counts, FRTS >> 12) are not
			# edited to suit this compiler. Everything else stays an error.
			'/wd4244', '/wd4267',
			"/I$(Join-Path $root 'windows')", "/I$engine")
		$engineSource = @((Join-Path $engine 'gfw_eval.c'))
		if ($UnlockAttempt) {
			# The unmodified engine itself: FWSEC, Booter, selectors, reset.
			$engineSource += @('unlock_610.c', 'prep_610.c', 'layout_610.c', 'vbios_610.c') |
				ForEach-Object { Join-Path $engine $_ }
		}
		& (Join-Path $msvc 'bin\Hostx64\x64\cl.exe') @engineFlags "/Fo$($obj.Replace('\','/'))/" @engineSource
		if ($LASTEXITCODE -ne 0) { throw "cl.exe (engine) failed: $LASTEXITCODE" }
		$wdfLib = Join-Path $wdk 'Lib\wdf\kmdf\x64\1.35'
		$out = Join-Path $build 'gpuunlock_pnp.sys'
		$driverObjects = @('pnp_driver', 'pnp_dma', 'dma_owner', 'pnp_target', 'pnp_registry', 'pnp_txn', 'pnp_cold',
			'pnp_hal', 'pnp_pci_state', 'pnp_handoff', 'pnp_os_common', 'pnp_os_kernel') | ForEach-Object { "$obj\$_.obj" }
		$engineObjects = @($engineSource | ForEach-Object { Join-Path $obj (([IO.Path]::GetFileNameWithoutExtension($_)) + '.obj') })
		$linkArguments = @('/nologo', '/DRIVER', '/SUBSYSTEM:NATIVE', '/MACHINE:X64', '/ENTRY:FxDriverEntry',
			'/OPT:REF', '/OPT:ICF', "/OUT:$out", "/MAP:$(Join-Path $build 'gpuunlock_pnp.map')") +
			@($driverObjects) + $engineObjects +
			@("$wdfLib\wdfdriverentry.lib", "$wdfLib\wdfldr.lib", 'ntoskrnl.lib', 'hal.lib', 'BufferOverflowK.lib')
		Write-Verbose ($linkArguments -join ' ')
		& (Join-Path $msvc 'bin\Hostx64\x64\link.exe') @linkArguments
		if ($LASTEXITCODE -ne 0) { throw "link.exe failed: $LASTEXITCODE" }
		Copy-Item -LiteralPath (Join-Path $root 'windows\driver\gpuunlock_pnp.inf') -Destination $build -Force
		if ($UnlockAttempt) {
			Write-Host "built unsigned offline unlock-attempt PnP driver $out; not signed, installed or loaded"
		} else {
			Write-Host "built unsigned offline cold-entry PnP driver $out; not installed or loaded"
		}
		return
	}
	$out = Join-Path $build 'pnp_dma.lib'
	& (Join-Path $msvc 'bin\Hostx64\x64\lib.exe') /nologo /OUT:$out `
		"$obj\pnp_dma.obj" "$obj\dma_owner.obj" "$obj\pnp_target.obj"
	if ($LASTEXITCODE -ne 0) { throw "lib.exe failed: $LASTEXITCODE" }
	Write-Host "built offline library $out (no DriverEntry or install package)"
	return
}
throw 'Unsupported build target'
