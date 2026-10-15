param([switch]$MultipleDisks,[switch]$MixedStorage,[switch]$Uefi,[switch]$Hotplug,[switch]$SuperSpeed,[switch]$HighSpeed,[switch]$RawUsbBoot,[ValidateSet(512,4096)][int]$Sector=512,[string]$BootImage='')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$dir="$script:Build/verification/phase7c2"; New-Item -ItemType Directory -Force $dir | Out-Null
$tag="$Sector"+$(if ($Uefi) {'-uefi'} else {'-bios'})+$(if ($MultipleDisks) {'-multi'} else {''})+$(if ($MixedStorage) {'-mixed'} else {''})+$(if ($Hotplug) {'-hotplug'} else {''})+$(if ($SuperSpeed) {'-ss'} else {''})
if ($HighSpeed) { $tag+='-hs'; if ($SuperSpeed -or $RawUsbBoot) { throw 'HighSpeed requires a direct USB2 root topology.' } }
if ($RawUsbBoot) { $tag+='-raw-usb'; if (!$Uefi -or $SuperSpeed -or !$BootImage.EndsWith('.img')) { throw 'RawUsbBoot requires UEFI, USB2 hub topology and a raw .img BootImage.' } }
$image="$dir/disk-$Sector.img"
Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector',[string]$Sector,'--gpt')
$manifest=Get-Content ($image -replace '\.img$','.json') -Raw | ConvertFrom-Json
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
$serial="$dir/$tag-serial.log"; $errors="$dir/$tag-qemu.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
if (!$BootImage) { $BootImage="$script:Build/seyrix.iso" }
$boot=if ($BootImage.EndsWith('.img')) { @('-drive if=none,id=bootdisk,format=raw,snapshot=on,file="'+$BootImage+'"','-device ide-hd,drive=bootdisk,bus=ide.0','-boot c') } else { @('-cdrom "'+$BootImage+'"','-boot d') }
if ($RawUsbBoot) { $boot=@('-drive if=none,id=bootdisk,format=raw,snapshot=on,file="'+$BootImage+'"','-device usb-storage,id=bootusb,drive=bootdisk,bus=xhci.0,port=2.3','-boot c') }
$usbPort=if ($SuperSpeed -or $HighSpeed) {'2'} else {'2.1'}
$secondPort=if ($SuperSpeed -or $HighSpeed) {'3'} else {'2.2'}
$arguments=@('-machine q35,i8042=off','-accel tcg','-m 512M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),"-qmp tcp:127.0.0.1:${port},server=on,wait=off",
    ('-device qemu-xhci,id=xhci'+$(if ($HighSpeed) {',p3=1'} else {''})),'-device usb-kbd,id=keys,bus=xhci.0,port=1')+
    $(if (!$SuperSpeed -and !$HighSpeed) {@('-device usb-hub,id=storagehub,bus=xhci.0,port=2,ports=4')} else {@()})+@(
    ('-drive if=none,id=usbdisk0,format=raw,readonly=on,file="{0}"' -f $image),"-device usb-storage,id=usb0,drive=usbdisk0,bus=xhci.0,port=$usbPort,logical_block_size=$Sector,physical_block_size=$Sector")+$boot
if ($MultipleDisks) { $arguments+=@('-drive if=none,id=usbdisk1,format=raw,readonly=on,file="'+$image+'"',"-device usb-storage,id=usb1,drive=usbdisk1,bus=xhci.0,port=$secondPort,logical_block_size=$Sector,physical_block_size=$Sector") }
if ($MixedStorage) {
    $arguments+=@('-drive if=none,id=satadisk,format=raw,snapshot=on,file="'+$image+'"','-device ide-hd,drive=satadisk,bus=ide.1',
        '-device nvme,id=nvme0,serial=USBMIX','-drive if=none,id=nvmedisk,format=raw,readonly=on,file="'+$image+'"',"-device nvme-ns,drive=nvmedisk,bus=nvme0,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector")
}
if ($Uefi) {
    $firmware=Get-UefiFirmware; $vars="$dir/$tag-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"','-drive if=pflash,format=raw,file="'+$vars+'"')
}
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $errors -WindowStyle Hidden -PassThru
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) { try { $client.Connect('127.0.0.1',$port) } catch { if ($qemu.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw "QEMU connection: $(Get-Content $errors -Raw)" }; Start-Sleep -Milliseconds 100 } }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true; $null=$reader.ReadLine()
    function Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
        do { $reply=$reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json) }; return $reply
    }
    $null=Qmp @{execute='qmp_capabilities'}
    function AwaitText($expected,$after=0) {
        $until=[DateTime]::UtcNow.AddSeconds(45)
        do {
            $s=''; if (Test-Path $serial) { $s=""+(Get-Content -LiteralPath $serial -Raw) }
            if ($s -match 'PANIC|Unhandled kernel exception') { throw $s }
            if ($s.Length -ge $after -and $s.Substring($after).Contains($expected)) { return $s }
            if ($qemu.HasExited) { throw "QEMU exited: $(Get-Content $errors -Raw)" }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Waiting for $expected : $s"
    }
    $null=AwaitText '$ '
    $null=AwaitText 'USB GPT usb0: OK'
    if ($HighSpeed) { $null=AwaitText 'USB decoded speed: 0x0000000000000003' }
    if ($SuperSpeed) { $null=AwaitText 'USB decoded speed: 0x0000000000000004' }
    $keys=@{' '='spc'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; "`n"='ret'}
    function Command($command,$expected) {
        $offset=([string](Get-Content $serial -Raw)).Length
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c; if ($keys.ContainsKey($key)) { $key=$keys[$key] }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 30"}}
            Start-Sleep -Milliseconds 60
        }
        $result=AwaitText $expected $offset
        if ($command -ne 'exit') { $result=AwaitText '$ ' $offset }
        return $result.Substring($offset)
    }
    $s=Command 'storage' 'USB:'
    if (!$s.Contains('usb0p1') -or !$s.Contains('Partitions: 1')) { throw 'USB geometry/GPT reporting missing.' }
    if ($MultipleDisks -and !$s.Contains('usb1p1')) { throw 'Second USB disk missing.' }
    $s=Command 'storage readtest' 'READ TEST PASS'
    foreach ($name in (@('usb0')+$(if ($MultipleDisks) {@('usb1')} else {@()})+$(if ($RawUsbBoot) {@('usb'+(1+[int]$MultipleDisks.IsPresent))} else {@()})+$(if ($MixedStorage) {@('nvme0n1','sata0')} else {@()}))) {
        if (!$s.Contains("READ TEST PASS: $name") -or !$s.Contains('completion=BLOCK_OK')) { throw "Missing production readtest for $name : $s" }
    }
    $null=Command 'mount usb0p1 /' 'Mounted FAT32 read-only.'
    $null=Command 'ls /' 'TAIL.TXT'
    $null=Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    $null=Command 'stat /hello.txt' "/hello.txt file bytes: $($manifest.'/hello.txt'.size)"
    $large=$manifest.'/tests/large.bin'
    $null=Command 'checksum /tests/large.bin' "FNV1a64 $($large.fnv1a64) bytes $($large.size)"
    $null=Command '/initramfs/bin/fatfiletest' 'PASS: FAT32 native descriptors, offsets, EOF, usercopy, read-only rejection and leaked-exit probe.'
    if ($Hotplug) {
        $null=Qmp @{execute='device_del';arguments=@{id='usb0'}}
        Start-Sleep -Milliseconds 600
        $null=Command 'checksum /tests/large.bin' 'Cannot open file.'
        $null=Command 'echo keyboard survives disconnect' 'keyboard survives disconnect'
    }
    $null=Command 'umount' 'Initramfs root restored.'
    if ($Hotplug) {
        $null=AwaitText 'device detached, slot and DMA retired'
        $s=Command 'storage' 'USB:'
        if ($s.Contains('usb0')) { throw 'Stale USB root/partition after unmount.' }
        $null=Qmp @{execute='blockdev-add';arguments=@{driver='raw';'node-name'='usbreplug';'read-only'=$true;file=@{driver='file';filename=$image}}}
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-storage';id='usbnew';drive='usbreplug';bus='xhci.0';port=$usbPort;logical_block_size=$Sector;physical_block_size=$Sector}}
        $new='usb'+(1+[int]$MultipleDisks.IsPresent+[int]$RawUsbBoot.IsPresent)
        $null=AwaitText "USB GPT ${new}: OK"
        $null=Command "mount ${new}p1 /" 'Mounted FAT32 read-only.'
        $null=Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
        $null=Command 'umount' 'Initramfs root restored.'
    }
    $stats=(Qmp @{execute='query-blockstats'}).return
    $stats | ConvertTo-Json -Depth 20 | Set-Content "$dir/$tag-blockstats.json"
    foreach ($disk in $stats) {
        if ($null -eq $disk.stats.flush_operations) { throw 'QEMU did not expose flush operation counts.' }
        if ($disk.stats.wr_operations -ne 0 -or $disk.stats.wr_bytes -ne 0 -or $disk.stats.flush_operations -ne 0) { throw 'Disk writes or flushes observed.' }
    }
    if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $hash) { throw 'Read-only image changed.' }
    $null=Command 'exit' 'Phase5C interactive session recovered.'
    $final=Get-Content $serial -Raw
    foreach ($marker in @('Phase5C open handles final: 0x0000000000000000','Phase5C process slots final: 0x0000000000000000')) { if (!$final.Contains($marker)) { throw "Lifecycle failure: $marker" } }
    if ($final -notmatch 'Phase5C PMM baseline: 0x([0-9a-f]+)') { throw 'Missing PMM baseline.' }; $pmmBefore=$Matches[1]
    if ($final -notmatch 'Phase5C PMM final: 0x([0-9a-f]+)' -or $Matches[1] -ne $pmmBefore) { throw 'USB storage changed PMM ownership.' }
    foreach ($marker in @('Phase6A unexpected events: 0x0000000000000000','Phase6A USB errors: 0x0000000000000000','Phase6A resident DMA pages: 0x0000000000000034','Phase6B4 active USB keyboards: 0x0000000000000001')) { if (!$final.Contains($marker)) { throw "USB accounting failure: $marker" } }
    @{status='PASS';tag=$tag;wholeBootDiskWrites=0;imageHash=$hash;usbKeyboard=$true;gpt=$true;fat32=$true;hotplug=$Hotplug.IsPresent} | ConvertTo-Json | Set-Content "$dir/$tag-results.json"
    Write-Host "PASS: USB storage $tag production readtest, GPT/FAT32 normal shell, USB keyboard, zero disk writes and lifecycle."
} finally { $client.Dispose(); if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }
