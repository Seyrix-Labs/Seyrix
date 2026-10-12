param([Parameter(Mandatory=$true)][string]$Path)
. "$PSScriptRoot/Common.ps1"
$b = [IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Path).Path)
function U16($at) { [BitConverter]::ToUInt16($b,$at) }
function U32($at) { [BitConverter]::ToUInt32($b,$at) }
function U64($at) { [BitConverter]::ToUInt64($b,$at) }
if ($b.Length -lt 64 -or (U32 0) -ne 0x464c457f -or $b[4] -ne 2 -or $b[5] -ne 1 -or $b[6] -ne 1 -or (U16 16) -ne 2 -or (U16 18) -ne 62 -or (U32 20) -ne 1 -or (U32 48) -or (U16 52) -ne 64 -or (U16 54) -ne 56) { throw 'Unsupported native ELF header.' }
foreach ($i in 7..15) { if ($b[$i]) { throw 'Unsupported ELF ABI.' } }
$entry = U64 24; $off = U64 32; $count = U16 56
if ($b.Length -gt 16*1024*1024 -or $off -lt 64) { throw 'Invalid image size/header offset.' }
if (!$count -or $count -gt 128 -or $off -gt $b.Length -or 56L*$count -gt $b.Length-$off) { throw 'Invalid program-header table.' }
$ranges = @(); $entryOk = $false; $pages = 0L
for ($i=0; $i -lt $count; ++$i) {
    $at = [int]($off + 56L*$i); $type = U32 $at; $flags = U32 ($at+4)
    $file = U64 ($at+8); $va = U64 ($at+16); $filesz = U64 ($at+32); $memsz = U64 ($at+40); $align = U64 ($at+48)
    if ($file -gt $b.Length -or $filesz -gt $b.Length-$file -or $memsz -gt [UInt64]::MaxValue-$va) { throw 'Invalid header extent.' }
    if ($type -ne 1) {
        if ($type -notin @(0,4,6)) { throw 'Unsupported ELF feature (dynamic/TLS/PIE are forbidden).' }
        if ($type -eq 6 -and ($file -ne $off -or $filesz -ne 56L*$count)) { throw 'Invalid PHDR extent.' }
        continue
    }
    if (!$memsz -or $filesz -gt $memsz -or $va -lt 0x400000 -or $va -ge 0x80000000L -or $memsz -gt 0x80000000L-$va -or ($flags -band 0xfffffff8L) -or !($flags -band 4) -or ($flags -band 3) -eq 3) { throw 'Invalid LOAD range/permissions.' }
    if ($align -gt 1 -and (($align -band ($align-1)) -or ($va % $align) -ne ($file % $align))) { throw 'Invalid segment alignment.' }
    $first = $va - ($va % 4096); $last = [UInt64]([Math]::Ceiling(($va+$memsz)/4096.0)*4096)
    if ($first -lt 0x70080000L -and $last -gt 0x70000000L) { throw 'Stack arena overlap.' }
    foreach ($range in $ranges) { if ($first -lt $range.last -and $range.first -lt $last) { throw 'Page-overlapping LOAD segments.' } }
    $ranges += @{first=$first;last=$last}; $pages += ($last-$first)/4096
    if ($pages -gt 1023) { throw 'Application exceeds frame budget including initial stack.' }
    if (($flags -band 1) -and $entry -ge $va -and $entry-$va -lt $filesz) { $entryOk = $true }
}
if (!$entryOk) { throw 'Entry must be file-backed executable code.' }
Write-Host "PASS: validated native ET_EXEC ELF64 ($pages pages): $Path"
