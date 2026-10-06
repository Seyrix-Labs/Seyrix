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
$userPath = Join-Path $script:Build 'hello.elf'
$user = [IO.File]::ReadAllBytes($userPath)
if ($user.Length -lt 64 -or $user[0] -ne 0x7f -or $user[1] -ne 0x45 -or $user[2] -ne 0x4c -or $user[3] -ne 0x46 -or $user[4] -ne 2 -or $user[5] -ne 1 -or
    [BitConverter]::ToUInt16($user,16) -ne 2 -or [BitConverter]::ToUInt16($user,18) -ne 62) { throw 'Expected independent static x86-64 ELF64 hello application.' }
$uEntry = [BitConverter]::ToUInt64($user,24); $uOff = [BitConverter]::ToUInt64($user,32)
$uEnt = [BitConverter]::ToUInt16($user,54); $uCount = [BitConverter]::ToUInt16($user,56)
if ($uEnt -ne 56 -or $uOff -gt $user.Length -or ($uCount * $uEnt) -gt ($user.Length - $uOff)) { throw 'Invalid userspace program-header table.' }
$uLoads = 0; $uExecutable = $false; $uWritable = $false; $userEnd = [UInt64]2147483648
for ($i = 0; $i -lt $uCount; ++$i) {
    $at = [int]($uOff + $i * $uEnt); $type = [BitConverter]::ToUInt32($user,$at); $flags = [BitConverter]::ToUInt32($user,$at+4)
    if ($type -in @(2,3)) { throw 'Dynamic userspace executable is unsupported.' }
    if ($type -ne 1) { continue }
    ++$uLoads
    if (($flags -band 3) -eq 3) { throw 'Userspace ELF has a W+X segment.' }
    $off = [BitConverter]::ToUInt64($user,$at+8); $va = [BitConverter]::ToUInt64($user,$at+16)
    $filesz = [BitConverter]::ToUInt64($user,$at+32); $memsz = [BitConverter]::ToUInt64($user,$at+40)
    if ($filesz -gt $memsz -or $off -gt $user.Length -or $filesz -gt ($user.Length - $off) -or $va -lt [UInt64]4194304 -or $va -ge $userEnd -or $memsz -gt ($userEnd - $va)) { throw 'Invalid userspace LOAD extent.' }
    if (($flags -band 1) -and $uEntry -ge $va -and ($uEntry - $va) -lt $memsz) { $uExecutable = $true }
    if (($flags -band 2) -and -not ($flags -band 1)) { $uWritable = $true }
}
if ($uLoads -ne 2 -or !$uExecutable -or !$uWritable) { throw 'Userspace entry, writable data or LOAD layout is invalid.' }
Write-Host ('PASS: independent static hello ELF, two non-W+X LOAD segments, executable entry 0x{0:x}.' -f $uEntry)
