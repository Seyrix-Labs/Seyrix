. "$PSScriptRoot/../scripts/Common.ps1"
$path = Join-Path $script:Build 'seyrix-kernel.elf'
$bytes = [IO.File]::ReadAllBytes($path)
if ($bytes.Length -lt 64 -or $bytes[0] -ne 0x7f -or $bytes[1] -ne 0x45 -or
    $bytes[2] -ne 0x4c -or $bytes[3] -ne 0x46 -or $bytes[4] -ne 2 -or $bytes[5] -ne 1) {
    throw 'Expected little-endian ELF64.'
}
if ([BitConverter]::ToUInt16($bytes, 16) -ne 2 -or [BitConverter]::ToUInt16($bytes, 18) -ne 62) {
    throw 'Expected x86-64 executable ELF.'
}
$entry = [BitConverter]::ToUInt64($bytes, 24)
$offset = [BitConverter]::ToUInt64($bytes, 32)
$size = [BitConverter]::ToUInt16($bytes, 54)
$count = [BitConverter]::ToUInt16($bytes, 56)
if ($size -ne 56 -or $offset -gt $bytes.Length -or ($count * $size) -gt ($bytes.Length - $offset)) {
    throw 'Invalid program-header table.'
}
$entryMapped = $false
$loads = 0
for ($i = 0; $i -lt $count; ++$i) {
    $at = [int]($offset + $i * $size)
    $type = [BitConverter]::ToUInt32($bytes, $at)
    $flags = [BitConverter]::ToUInt32($bytes, $at + 4)
    if ($type -in @(2, 3)) { throw 'Hosted dynamic/interpreter segment found.' }
    if ($type -eq 1) {
        ++$loads
        if (($flags -band 3) -eq 3) { throw 'Writable executable LOAD segment.' }
        $fileOffset = [BitConverter]::ToUInt64($bytes, $at + 8)
        $address = [BitConverter]::ToUInt64($bytes, $at + 16)
        $fileSize = [BitConverter]::ToUInt64($bytes, $at + 32)
        $memorySize = [BitConverter]::ToUInt64($bytes, $at + 40)
        if ($fileSize -gt $memorySize -or $fileOffset -gt $bytes.Length -or $fileSize -gt ($bytes.Length - $fileOffset)) {
            throw 'Invalid LOAD extent.'
        }
        if (($flags -band 1) -and $entry -ge $address -and ($entry - $address) -lt $memorySize) { $entryMapped = $true }
    }
}
if (!$entryMapped -or $loads -ne 4) { throw 'Entry or segment layout differs from Phase 0 contract.' }
Write-Host ('PASS: static x86-64 ELF, four non-W+X LOAD segments, executable entry 0x{0:x}.' -f $entry)
