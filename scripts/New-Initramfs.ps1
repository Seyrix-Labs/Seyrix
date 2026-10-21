param([switch]$Phase8A, [switch]$Phase8E,[switch]$Phase8F,[switch]$Phase8G,[switch]$Phase9A,[switch]$Hardening)
. "$PSScriptRoot/Common.ps1"
$entries = @(
    @{Path='/bin'; Type=1; Data=[byte[]]@()},
    @{Path='/etc'; Type=1; Data=[byte[]]@()},
    @{Path='/test'; Type=1; Data=[byte[]]@()}
)
foreach ($app in @('hello','filetest','fatfiletest','sh','abihello','ttytest','ttyfault','ttyprogress')) {
    $path = "$script:Build/$app.elf"
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing required executable: $path" }
    $entries += @{Path="/bin/$app"; Type=0; Data=[IO.File]::ReadAllBytes($path)}
}
if ($Hardening) { $entries+=@{Path='/bin/hardening';Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/hardening.elf")} }
if ($Phase8A) { $entries+=@{Path='/bin/sxfstest';Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/sxfstest.elf")} }
if ($Phase8F) {
    $entries += @{Path='/bin/graphicsdemo';Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/graphicsdemo.elf")}
    if (!$Phase8G) { $entries += @{Path='/bin/ipcclient';Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/ipcclient.elf")} }
}
if ($Phase8G) {
    $entries += @{Path='/bin/ipcbad';Type=0;Data=[Text.Encoding]::ASCII.GetBytes('invalid ELF')}
    foreach ($app in @('ipcserver','ipcclient')) {
        $entries += @{Path="/bin/$app";Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/$app.elf")}
    }
}
if ($Phase9A) {
    foreach ($app in @('aerocomp','aero-one','aero-two','aero-ui-demo')) {
        $entries += @{Path="/bin/$app";Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/$app.elf")}
    }
    $entries += @{Path='/bin/aero-cpp-test';Type=0;Data=[IO.File]::ReadAllBytes("$script:Build/aero-cpp-test.elf")}
}
if ($Phase8E) {
    $native = [IO.File]::ReadAllBytes("$script:Build/nativehello.elf")
    $entries += @{Path='/bin/nativehello';Type=0;Data=$native}
    $entries += @{Path='/bin/badelf';Type=0;Data=[Text.Encoding]::ASCII.GetBytes('invalid ELF')}
    $entries += @{Path='/test/noexec';Type=0;Data=$native}
}
$entries += @{Path='/etc/seyrix-release'; Type=0; Data=[Text.Encoding]::ASCII.GetBytes("Seyrix Phase 5B`n")}
$entries += @{Path='/test/readme.txt'; Type=0; Data=[Text.Encoding]::ASCII.GetBytes("Read-only native file I/O works.`n")}
$stream = [IO.MemoryStream]::new()
$writer = [IO.BinaryWriter]::new($stream)
try {
    $writer.Write([uint32]0x31525853); $writer.Write([uint32]$entries.Count)
    $offset = [uint64](8 + 152 * $entries.Count)
    foreach ($entry in $entries) {
        $name = [byte[]]::new(128)
        $bytes = [Text.Encoding]::ASCII.GetBytes($entry.Path)
        [Array]::Copy($bytes, $name, $bytes.Length)
        $writer.Write($name); $writer.Write($offset); $writer.Write([uint64]$entry.Data.Length)
        $writer.Write([uint32]$entry.Type); $writer.Write([uint32]0)
        $offset += $entry.Data.Length
    }
    foreach ($entry in $entries) { $writer.Write([byte[]]$entry.Data) }
    [IO.File]::WriteAllBytes("$script:Build/initramfs.sxr", $stream.ToArray())
} finally { $writer.Dispose(); $stream.Dispose() }
Write-Host "Built initramfs with $($entries.Count) entries, $offset bytes."
