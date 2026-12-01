# Modified for Unlatched, 2026-11-30: public source notices, synthetic reference identity or portable host paths; see MODIFICATIONS.md.
# SPDX-License-Identifier: GPL-2.0-only
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Convert-GuGuid($Value) { ([guid]$Value).ToString('D').ToLowerInvariant() }
function Get-Gu970ExpectedPartitions {
    @(
        [ordered]@{number=1;guid='22222222-2222-4222-8222-222222222222';type='c12a7328-f81f-11d2-ba4b-00a0c93ec93b';letter='';offset=[uint64]1048576;size=[uint64]104857600}
        [ordered]@{number=2;guid='44444444-4444-4444-8444-444444444444';type='e3c9e316-0b5c-4db8-817d-f92df00215ae';letter='';offset=[uint64]105906176;size=[uint64]16777216}
        [ordered]@{number=3;guid='55555555-5555-4555-8555-555555555555';type='ebd0a0a2-b9e5-4433-87c0-68b6b72699c7';letter='C';offset=[uint64]122683392;size=[uint64]321210286080}
        [ordered]@{number=4;guid='66666666-6666-4666-8666-666666666666';type='ebd0a0a2-b9e5-4433-87c0-68b6b72699c7';letter='D';offset=[uint64]322139324416;size=[uint64]644245094400}
    )
}
function Convert-Gu970Partition($Partition) {
    $letter = ([string]$Partition.DriveLetter).Trim([char]0)
    [ordered]@{number=[int]$Partition.PartitionNumber;guid=(Convert-GuGuid $Partition.Guid);
        type=(Convert-GuGuid $Partition.GptType);letter=$letter;
        offset=[uint64]$Partition.Offset;size=[uint64]$Partition.Size}
}
function Get-Gu970Disk {
    throw 'Public reference profile is not enrolled. Review and provision a local exact profile before deployment.'
    $matches = @(Get-Disk -ErrorAction Stop | Where-Object {
        ([string]$_.SerialNumber).Trim() -ceq 'PUBLIC_PROFILE_NOT_ENROLLED'
    })
    if ($matches.Count -ne 1) { throw 'Expected exactly one Samsung 970 with the pinned serial.' }
    $disk = $matches[0]
    if ([string]$disk.FriendlyName -cne 'Samsung SSD 970 EVO Plus 1TB' -or
        (Convert-GuGuid $disk.Guid) -ne '33333333-3333-4333-8333-333333333333' -or
        [string]$disk.UniqueId -cne 'PUBLIC_PROFILE_NOT_ENROLLED' -or
        [uint64]$disk.Size -ne 1000204886016 -or [string]$disk.PartitionStyle -ne 'GPT' -or
        [uint32]$disk.LogicalSectorSize -ne 512 -or [uint32]$disk.PhysicalSectorSize -ne 4096 -or
        $disk.IsOffline -or $disk.IsReadOnly -or [string]$disk.HealthStatus -ne 'Healthy' -or
        [string]$disk.OperationalStatus -ne 'Online' -or -not $disk.IsBoot -or -not $disk.IsSystem) {
        throw 'Pinned 970 disk identity, geometry or readiness differs.'
    }
    $disk
}
function Get-UaIdentity {
    $disk=Get-Gu970Disk
    $parts=@(Get-Partition -DiskNumber $disk.Number -ErrorAction Stop)
    if($parts.Count -ne 5){throw 'Expected exactly five partitions on the pinned disk.'}
    foreach($old in @(Get-Gu970ExpectedPartitions)){
        $found=@($parts | Where-Object {(Convert-GuGuid $_.Guid) -ceq $old.guid})
        if($found.Count -ne 1){throw 'Original GUID is missing or duplicated.'}
        $actual=Convert-Gu970Partition $found[0]
        foreach($field in @('guid','type','letter','offset','size')){
            if([string]$actual[$field] -cne [string]$old[$field]){throw "Original partition identity/geometry changed: $($old.guid) $field"}
        }
    }
    $new=@($parts | Where-Object {(Convert-GuGuid $_.Guid) -ceq '11111111-1111-4111-8111-111111111111'})
    if($new.Count -ne 1){throw 'New ESP GUID is missing or duplicated.'}
    $partition=Convert-Gu970Partition $new[0]
    if($partition.offset -ne 321332969472 -or $partition.size -ne 805306368 -or $partition.type -cne 'c12a7328-f81f-11d2-ba4b-00a0c93ec93b' -or $partition.letter){throw 'New ESP identity/geometry differs.'}
    if(@($parts.PartitionNumber | Sort-Object -Unique).Count -ne 5 -or @($parts | Where-Object {$_.DiskNumber -ne $disk.Number -or $_.PartitionNumber -le 0}).Count){throw 'Invalid partition association/numbering.'}
    $volumes=@(Get-CimInstance Win32_Volume -ErrorAction Stop | Where-Object {
        $_.DeviceID -ieq '\\?\Volume{11111111-1111-4111-8111-111111111111}\'
    })
    if($volumes.Count -ne 1 -or $volumes[0].Label -cne 'GU_INTERNAL' -or $volumes[0].FileSystem -cne 'FAT32' -or
        $volumes[0].BlockSize -ne 4096 -or $volumes[0].Capacity -lt 790000000 -or $volumes[0].Capacity -gt 805306368){throw 'Pinned FAT32 volume differs.'}
    [ordered]@{disk_guid=[string]$disk.Guid;disk_serial=[string]$disk.SerialNumber;
        partition=$partition;all_partitions=@($parts | Sort-Object Offset | ForEach-Object {Convert-Gu970Partition $_});
        volume=$volumes[0] | Select-Object DeviceID,Label,FileSystem,BlockSize,Capacity,FreeSpace}
}
