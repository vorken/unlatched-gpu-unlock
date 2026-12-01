# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
param([string]$Toolchain=(Join-Path $PSScriptRoot '../../tools-cache/llvm-mingw-20261020-ucrt-x86_64'))
$ErrorActionPreference='Stop'
$out=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../verification/bootstrap-build'))
New-Item -ItemType Directory -Path $out -Force | Out-Null
$objects=@()
foreach($source in @('bootstrap.c','runtime.c')){
 $obj=Join-Path $out ($source+'.obj')
 & (Join-Path $Toolchain 'bin/clang.exe') -target x86_64-pc-windows-msvc -std=c11 -D__KERNEL__ -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone -fshort-wchar -Os -Wall -Wextra -Werror -Wno-unused-function -I (Join-Path $PSScriptRoot 'compat') -I (Join-Path $PSScriptRoot 'deps/edk2/MdePkg/Include') -I (Join-Path $PSScriptRoot 'deps/edk2/MdePkg/Include/X64') -c (Join-Path $PSScriptRoot $source) -o $obj
 if($LASTEXITCODE -ne 0){throw "Compile failed: $source"};$objects+=$obj
}
$efi=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../payload/AUTO-BOOT.efi'));$map=Join-Path $out 'AUTO-BOOT.map'
& (Join-Path $Toolchain 'bin/ld.lld.exe') -flavor link /nologo /nodefaultlib /subsystem:efi_application /entry:bootstrap_main /machine:x64 /base:0 /dynamicbase /nxcompat /timestamp:0 /opt:ref /opt:icf "/map:$map" "/out:$efi" @objects
if($LASTEXITCODE -ne 0){throw 'Link failed'}
& python (Join-Path $PSScriptRoot 'verify_bootstrap.py') $efi $map --output (Join-Path $out 'PE.json')
if($LASTEXITCODE -ne 0){throw 'Bootstrap PE validation failed'}
