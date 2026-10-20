param([switch]$Phase8F)
. "$PSScriptRoot/../scripts/Common.ps1"
$bytes = [IO.File]::ReadAllBytes("$script:Build/initramfs.sxr")
if ($bytes.Length -lt 8 -or [BitConverter]::ToUInt32($bytes,0) -ne 0x31525853) { throw 'Invalid SXR1 header.' }
$count = [BitConverter]::ToUInt32($bytes,4)
if ($count -ne (13 + 2 * [int]$Phase8F.IsPresent) -or $bytes.Length -lt 8 + 152 * $count) { throw 'Invalid archive record count/range.' }
$next = [uint64](8 + 152 * $count)
$seen = @{}
for ($i = 0; $i -lt $count; ++$i) {
    $at = 8 + 152 * $i
    $end = 0
    while ($end -lt 128 -and $bytes[$at + $end] -ne 0) { ++$end }
    if ($end -eq 128) { throw 'Unterminated archive path.' }
    $path = [Text.Encoding]::ASCII.GetString($bytes,$at,$end)
    for ($z = $end; $z -lt 128; ++$z) { if ($bytes[$at + $z]) { throw 'Nonzero path padding.' } }
    if ($path -notmatch '^/(?:[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)?)(?:/[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)?)*$' -or $seen.ContainsKey($path)) { throw 'Invalid or duplicate archive path.' }
    $offset = [BitConverter]::ToUInt64($bytes,$at + 128)
    $size = [BitConverter]::ToUInt64($bytes,$at + 136)
    $type = [BitConverter]::ToUInt32($bytes,$at + 144)
    if ($offset -ne $next -or $offset -gt $bytes.Length -or $size -gt $bytes.Length - $offset -or $type -gt 1 -or [BitConverter]::ToUInt32($bytes,$at + 148) -ne 0 -or ($type -eq 1 -and $size -ne 0)) { throw 'Invalid record bounds/type.' }
    $parent = $path.Substring(0,$path.LastIndexOf('/'))
    if ($parent -and (!$seen.ContainsKey($parent) -or $seen[$parent].Type -ne 1)) { throw 'Missing directory parent.' }
    $seen[$path] = @{Type=$type; Offset=$offset; Size=$size}
    $next += $size
}
if ($next -ne $bytes.Length) { throw 'Unexpected trailing archive bytes.' }
$apps = @('hello','filetest','fatfiletest','sh','abihello','ttytest','ttyfault','ttyprogress')
if ($Phase8F) { $apps += @('graphicsdemo','ipcclient') }
foreach ($app in $apps) {
    $record = $seen["/bin/$app"]
    $elf = [IO.File]::ReadAllBytes("$script:Build/$app.elf")
    if (!$record -or $record.Type -ne 0 -or $record.Size -ne $elf.Length) { throw "Missing executable $app" }
    for ($i = 0; $i -lt $elf.Length; ++$i) { if ($bytes[$record.Offset + $i] -ne $elf[$i]) { throw "Archive executable content mismatch: $app" } }
    if ($elf.Length -lt 64 -or [BitConverter]::ToUInt32($elf,0) -ne 0x464c457f -or $elf[4] -ne 2 -or $elf[5] -ne 1 -or [BitConverter]::ToUInt16($elf,16) -ne 2 -or [BitConverter]::ToUInt16($elf,18) -ne 62) { throw 'Invalid native ELF.' }
    $entry = [BitConverter]::ToUInt64($elf,24); $ph = [BitConverter]::ToUInt64($elf,32)
    $num = [BitConverter]::ToUInt16($elf,56); $entryOk = $false; $loads = 0
    if ([BitConverter]::ToUInt16($elf,54) -ne 56 -or $ph -gt $elf.Length -or 56 * $num -gt $elf.Length - $ph) { throw 'Invalid ELF program headers.' }
    for ($j = 0; $j -lt $num; ++$j) {
        $at = [int]($ph + 56 * $j); $kind = [BitConverter]::ToUInt32($elf,$at)
        if ($kind -ne 1) { throw 'Expected static LOAD-only user executable.' }
        $flags = [BitConverter]::ToUInt32($elf,$at + 4); $address = [BitConverter]::ToUInt64($elf,$at + 16)
        $length = [BitConverter]::ToUInt64($elf,$at + 40)
        if (($flags -band 3) -eq 3 -or $address -lt 0x400000 -or $address -gt 2147483648 -or $length -gt 2147483648 - $address) { throw 'Unsafe ELF segment.' }
        if (($flags -band 1) -and $entry -ge $address -and $entry - $address -lt $length) { $entryOk = $true }
        ++$loads
    }
    if ($loads -ne 2 -or !$entryOk) { throw 'Missing executable entry or two LOAD segments.' }
}
foreach ($pair in @(@('/etc/seyrix-release',"Seyrix Phase 5B`n"), @('/test/readme.txt',"Read-only native file I/O works.`n"))) {
    $record = $seen[$pair[0]]
    if (!$record -or [Text.Encoding]::ASCII.GetString($bytes,[int]$record.Offset,[int]$record.Size) -cne $pair[1]) { throw 'Archive text content mismatch.' }
}
Write-Host "PASS: inspected all $count initramfs records, exact ELF bytes, static permissions and text contents ($next bytes)."
