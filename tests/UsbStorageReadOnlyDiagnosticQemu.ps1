param([string]$Iso='',[string]$RawUsbImage='')
. "$PSScriptRoot/../scripts/Common.ps1"
if ($Iso -and $RawUsbImage) { throw 'Select either the diagnostic ISO or raw USB image, not both.' }
$rawBoot=[bool]$RawUsbImage
if (!$rawBoot -and !$Iso) { $Iso="$script:Build/seyrix.iso" }
if ($rawBoot -and [IO.Path]::GetExtension($RawUsbImage) -ine '.img') { throw 'RawUsbImage must be a raw .img file.' }
if ($rawBoot -and !(Test-Path -LiteralPath $RawUsbImage -PathType Leaf)) { throw "Missing diagnostic raw USB image: $RawUsbImage" }
if (!$rawBoot -and !(Test-Path -LiteralPath $Iso -PathType Leaf)) { throw "Missing diagnostic ISO: $Iso" }
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$dir="$script:Build/verification/usb-storage-readonly-diagnostic"
New-Item -ItemType Directory -Force $dir | Out-Null
$image=if ($rawBoot) { "$dir/mbr-fat32-160gb-disposable.img" } else { "$dir/mbr-fat32-disposable.img" }
Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector','512','--mbr')
function Get-PrefixSha256([string]$Path,[long]$Length) {
    $sha=[Security.Cryptography.SHA256]::Create(); $stream=[IO.File]::OpenRead($Path); $buffer=New-Object byte[] 65536
    try {
        $remaining=$Length
        while ($remaining -gt 0) {
            $want=[int][Math]::Min($buffer.Length,$remaining); $read=$stream.Read($buffer,0,$want)
            if (!$read) { throw "Unexpected EOF hashing $Path" }
            $null=$sha.TransformBlock($buffer,0,$read,$buffer,0); $remaining-=$read
        }
        $null=$sha.TransformFinalBlock([byte[]]@(),0,0)
        return [BitConverter]::ToString($sha.Hash).Replace('-','').ToLowerInvariant()
    } finally { $stream.Dispose(); $sha.Dispose() }
}
$fixtureBytes=(Get-Item -LiteralPath $image).Length
if ($rawBoot) {
    $fsutil=Find-Tool 'fsutil.exe' 'SEYRIX_FSUTIL'
    Invoke-Tool $fsutil @('sparse','setflag',$image)
    $targetStream=[IO.File]::OpenWrite($image)
    try { $targetStream.SetLength([long]160000000000) } finally { $targetStream.Dispose() }
    if ((Get-Item -LiteralPath $image).Length -ne 160000000000) { throw 'QEMU target fixture is not exactly 160 GB.' }
    $before=Get-PrefixSha256 $image $fixtureBytes
    $sparseStatus=& $fsutil sparse queryflag $image
    if ($LASTEXITCODE -ne 0 -or ($sparseStatus -notmatch 'sparse')) { throw 'The 160 GB QEMU target fixture is not sparse.' }
    $bootImageBefore=(Get-FileHash -LiteralPath $RawUsbImage -Algorithm SHA256).Hash
} else {
    $before=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
    $bootImageBefore=$null
}
$serial="$dir/serial.log"; $errors="$dir/qemu.log"
if (Test-Path $serial) { Remove-Item -LiteralPath $serial -Force }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$arguments=@('-machine q35,i8042=off','-accel tcg','-m 256M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',
    ('-serial "file:{0}"' -f $serial),"-qmp tcp:127.0.0.1:${port},server=on,wait=off")
if ($rawBoot) {
    $firmware=Get-UefiFirmware; $vars="$dir/uefi-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-device qemu-xhci,id=xhci',
        ('-drive if=none,id=targetdisk,format=raw,file="{0}"' -f $image),
        '-device usb-storage,id=target,drive=targetdisk,bus=xhci.0,port=1,logical_block_size=512,physical_block_size=512',
        '-device usb-kbd,id=keys,bus=xhci.0,port=2',
        ('-drive if=none,id=bootdisk,format=raw,snapshot=on,file="{0}"' -f $RawUsbImage),
        '-device usb-storage,id=bootusb,drive=bootdisk,bus=xhci.0,port=3,removable=on,bootindex=1','-boot order=c',
        ('-drive if=pflash,format=raw,readonly=on,file="{0}"' -f $firmware.Code),
        ('-drive if=pflash,format=raw,file="{0}"' -f $vars))
} else {
    $arguments+=@(('-cdrom "{0}"' -f $Iso),'-boot d','-device qemu-xhci,id=xhci',
        ('-drive if=none,id=usbtest,format=raw,readonly=on,file="{0}"' -f $image),
        '-device usb-storage,drive=usbtest,bus=xhci.0,port=1','-device usb-kbd,bus=xhci.0,port=2')
}
$launch=@{FilePath=(Get-Qemu);ArgumentList=$arguments;RedirectStandardError=$errors;PassThru=$true}
if ($IsWindows) { $launch.WindowStyle='Hidden' }
$qemu=Start-Process @launch
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) {
        try { $client.Connect('127.0.0.1',$port) }
        catch { if ([DateTime]::UtcNow -gt $deadline -or $qemu.HasExited) { throw "QMP connection failed: $(Get-Content -LiteralPath $errors -Raw)" }; Start-Sleep -Milliseconds 100 }
    }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
    $null=$reader.ReadLine()
    function Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
        do { $reply=$reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 10) }
        return $reply
    }
    $null=Qmp @{execute='qmp_capabilities'}
    function AwaitText([string]$expected,[int]$offset=0) {
        $until=[DateTime]::UtcNow.AddSeconds(60)
        do {
            $text=''; if (Test-Path -LiteralPath $serial) { $text=Get-Content -LiteralPath $serial -Raw; if ($null -eq $text) { $text='' } }
            if ($text -match 'PANIC|Unhandled kernel exception') { throw $text }
            if ($text.Length -ge $offset -and $text.Substring($offset).Contains($expected)) { return $text }
            if ($qemu.HasExited) { throw "QEMU exited: $(Get-Content -LiteralPath $errors -Raw) $text" }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Timed out waiting for '$expected'; evidence: $serial"
    }
    $null=AwaitText 'USB-only read-only diagnostic: NVMe, AHCI and VirtIO block initialization disabled.'
    $null=AwaitText 'USB MBR usb0: primary partitions published'
    if ($rawBoot) { $null=AwaitText 'USB GPT usb1: OK' }
    $diagnostics=[string](Get-Content -LiteralPath $serial -Raw)
    foreach ($marker in @(
        'USB block usb0: registered read-only',
        'USB GPT usb0 scan: invalid; trying MBR',
        'MBR usb0 signature [511:510] (expected aa55): 0x000000000000aa55',
        'MBR usb0 entry 1 boot/type (boot high): 0x000000000000000c',
        'MBR usb0 entry 1 first LBA (512-byte units): 0x0000000000000040',
        'MBR usb0 entry 1: accepted as primary partition',
        'MBR usb0 scan result: valid',
        'MBR published child: usb0p1')) {
        if (!$diagnostics.Contains($marker)) { throw "Missing bounded storage diagnostic '$marker'. Evidence: $serial" }
    }
    $null=AwaitText '$ '
    $keys=@{' '='spc'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; "`n"='ret'}
    function Command([string]$command,[string]$expected) {
        $before=[string](Get-Content -LiteralPath $serial -Raw); $offset=$before.Length
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c; if ($keys.ContainsKey($key)) { $key=$keys[$key] }
            $null=Qmp @{execute='human-monitor-command';arguments=@{'command-line'="sendkey $key 30"}}
            Start-Sleep -Milliseconds 40
        }
        $null=AwaitText $expected $offset
        $text=AwaitText '$ ' $offset
        return $text.Substring($offset)
    }
    $text=Command 'storage' 'Partitions: 1'
    if (!$text.Contains('usb0') -or !$text.Contains('usb0p1') -or $text.Contains('sata0') -or $text.Contains('nvme0n1') -or $text.Contains('virtio0')) { throw "Storage selection/partition report is wrong: $text" }
    if ($rawBoot -and (!$text.Contains('usb1') -or !$text.Contains('usb1p1') -or !$text.Contains('blocks: 312500000'))) { throw "The distinct 160 GB USB target and boot USB were not both enumerated: $text" }
    if (!$text.Contains('usb0 read=yes write=no flush=no') -or !$text.Contains('usb0p1 read=yes write=no flush=no')) { throw "USB block root/partition is not reported read-only: $text" }
    if ($rawBoot -and (!$text.Contains('usb1 read=yes write=no flush=no') -or !$text.Contains('usb1p1 read=yes write=no flush=no'))) { throw "The raw UEFI boot USB is not reported read-only: $text" }
    $text=Command 'storage readtest' 'READ TEST PASS: usb0'
    if (!$text.Contains('READ TEST PASS') -or $text.Contains('sata0') -or $text.Contains('nvme0n1') -or $text.Contains('virtio0')) { throw "The read test did not stay on USB storage: $text" }
    if ($rawBoot -and (!$text.Contains('READ TEST PASS: usb0') -or !$text.Contains('READ TEST PASS: usb1') -or !$text.Contains('LBA=312499999'))) { throw "Read-only diagnostics did not read both USB devices through their final LBAs: $text" }
    $null=Command 'mount usb0p1 /' 'Mounted FAT32 read-only.'
    $null=Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    $null=Command 'umount' 'Initramfs root restored.'
    $stats=(Qmp @{execute='query-blockstats'}).return
    $stats | ConvertTo-Json -Depth 20 | Set-Content "$dir/$(if ($rawBoot) {'raw-uefi-'} else {''})blockstats.json"
    $usbStats=if ($rawBoot) { @($stats | Where-Object { $_.device -in @('targetdisk','bootdisk') }) } else { @($stats | Where-Object { $_.device -eq 'usbtest' }) }
    $expectedUsbStats=if ($rawBoot) { 2 } else { 1 }
    if ($usbStats.Count -ne $expectedUsbStats) { throw "QEMU block statistics did not identify all $expectedUsbStats USB storage backends." }
    foreach ($disk in $usbStats) {
        if ($null -eq $disk.stats.flush_operations) { throw 'QEMU did not expose flush operation counts; cannot prove the no-flush condition.' }
        if ($disk.stats.wr_operations -ne 0 -or $disk.stats.wr_bytes -ne 0 -or $disk.stats.flush_operations -ne 0) { throw "QEMU observed a write or flush: $($disk.stats | ConvertTo-Json -Compress)" }
    }
    if ($rawBoot) {
        if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }
        $qemu.WaitForExit()
        $bootImageAfter=(Get-FileHash -LiteralPath $RawUsbImage -Algorithm SHA256).Hash
        if ($bootImageAfter -ne $bootImageBefore) { throw 'Raw boot USB image changed.' }
        if ((Get-PrefixSha256 $image $fixtureBytes) -ne $before -or (Get-Item -LiteralPath $image).Length -ne 160000000000) { throw 'The disposable 160 GB USB target fixture changed.' }
        @{status='PASS';image=$RawUsbImage;imageSha256=$bootImageAfter;target=$image;targetBytes=(Get-Item -LiteralPath $image).Length;targetFixtureSha256=$before;boot='UEFI from raw USB';otherUsbDeviceEnumerated=$true;usbKeyboard=$true;mbr=$true;gptBootDisk=$true;otherBlockControllersInitialized=$false;usbWriteOperations=0;usbWriteBytes=0;usbFlushOperations=0;usbBackendsChecked=@($usbStats.device)} | ConvertTo-Json | Set-Content "$dir/raw-uefi-results.json"
        Write-Host 'PASS: read-only diagnostic boots from raw GPT/FAT32 UEFI USB, enumerates a separate 160 GB USB mass-storage target and USB keyboard, initializes no alternate block controllers, and issues no USB writes or flushes.'
    } else {
        if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $before) { throw 'Disposable USB backing image changed.' }
        @{status='PASS';image=$Iso;target=$image;sha256=$before;usbKeyboard=$true;mbr=$true;otherBlockControllersInitialized=$false;usbWriteOperations=0;usbWriteBytes=0;usbFlushOperations=0} | ConvertTo-Json | Set-Content "$dir/results.json"
        Write-Host 'PASS: read-only diagnostic boots from ISO, reads disposable USB MBR/FAT32 via xHCI and USB keyboard, initializes no alternate block controllers, and issues no USB writes or flushes.'
    }
} finally {
    $client.Dispose()
    if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }
    $qemu.WaitForExit()
}
