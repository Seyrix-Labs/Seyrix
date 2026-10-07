param([ValidateSet(512)][int]$Sector=512,[ValidateSet(512,4096)][int]$PhysicalSector=512,[switch]$Uefi,[string]$ExpectedIrq='MSI',[switch]$MultipleDisks,[switch]$MixedNvme,[switch]$RawUefi,[string]$BootImage='',[switch]$EmptyDisk,[switch]$NoDisk,[ValidateSet('none','root-loop','premature')][string]$Fault='none')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$dir="$script:Build/verification/phase7c1"; New-Item -ItemType Directory -Force $dir | Out-Null
$image="$dir/sata-$Sector-$Fault.img"
if (($EmptyDisk -or $NoDisk) -and ($MultipleDisks -or $MixedNvme -or $Fault -ne 'none')) { throw 'Empty/absent media cases require a single-disk configuration and no FAT fault.' }
if ($EmptyDisk) {
    $image="$dir/empty-sata.img"; $file=[IO.File]::Create($image); $file.SetLength(8MB); $file.Dispose(); $manifest=$null
} else {
    Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector',[string]$Sector,'--gpt')
    $manifest=Get-Content ($image -replace '\.img$','.json') -Raw | ConvertFrom-Json
}
$originalHash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
if (!$BootImage) { $BootImage="$script:Build/seyrix.iso" }
if ($RawUefi) { $Uefi=$true }
$tag="$Sector-$PhysicalSector-$ExpectedIrq"+$(if ($Uefi) {'-uefi'} else {'-bios'})
if ($Fault -ne 'none') { $tag+='-'+$Fault }
if ($MultipleDisks) { $tag+='-multi' }
if ($MixedNvme) { $tag+='-mixed' }
if ($RawUefi) { $tag+='-raw' }
if ($EmptyDisk) { $tag+='-empty' }
if ($NoDisk) { $tag+='-absent' }
$serial="$dir/$tag-serial.log"; $errorLog="$dir/$tag-qemu.log"
$trace="$dir/$tag-ata-trace.log"
Set-Content "$dir/ata-events.txt" @('ide_bus_exec_cmd','ahci_reset')
if (Test-Path $serial) { Remove-Item -LiteralPath $serial }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$ram=if ($MixedNvme -or $RawUefi) { 256 } else { 128 }
$arguments=@('-machine q35','-accel tcg',"-m ${ram}M",'-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),"-qmp tcp:127.0.0.1:${port},server=on,wait=off",
    ('-drive if=none,id=disk0,format=raw,snapshot=on,aio=threads,file="{0}"' -f $image),"-device ide-hd,drive=disk0,bus=ide.0,serial=SEYRIX7C0,logical_block_size=$Sector,physical_block_size=$PhysicalSector")
if ($NoDisk) { $arguments=$arguments[0..($arguments.Count-3)] }
$arguments+=('-trace events="{0}",file="{1}"' -f "$dir/ata-events.txt",$trace)
if ($MultipleDisks) { $arguments+=@(('-drive if=none,id=disk1,format=raw,snapshot=on,file="{0}"' -f $image),"-device ide-hd,drive=disk1,bus=ide.1,serial=SEYRIX7C1,logical_block_size=$Sector,physical_block_size=$PhysicalSector") }
if ($MixedNvme) { $arguments+=@('-device nvme,id=nvme0,serial=SEYRIX7CM',('-drive if=none,id=disk2,format=raw,readonly=on,file="{0}"' -f $image),"-device nvme-ns,drive=disk2,bus=nvme0,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector") }
if ($RawUefi) {
    $arguments+=@('-device qemu-xhci,id=bootusb',('-drive if=none,id=bootmedia,format=raw,readonly=on,file="{0}"' -f $BootImage),'-device usb-storage,bus=bootusb.0,drive=bootmedia,bootindex=1')
} else { $arguments+=@(('-cdrom "{0}"' -f $BootImage),'-boot d') }

if ($Uefi) {
    $firmware=Get-UefiFirmware; $vars="$dir/$tag-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"','-drive if=pflash,format=raw,file="'+$vars+'"')
}
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $errorLog -WindowStyle Hidden -PassThru
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) { if ($qemu.HasExited) { throw (Get-Content $errorLog -Raw) }; try { $client.Connect('127.0.0.1',$port) } catch { if ([DateTime]::UtcNow -gt $deadline) { throw }; Start-Sleep -Milliseconds 100 } }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true; $null=$reader.ReadLine()
    function Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
        do { $reply=$reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json) }; return $reply
    }
    $null=Qmp @{execute='qmp_capabilities'}
    function AwaitText($text,$after=0) {
        $until=[DateTime]::UtcNow.AddSeconds(60)
        do {
            $s=''; if (Test-Path $serial) { $s=""+(Get-Content -LiteralPath $serial -Raw) }
            if ($s -match 'PANIC|Unhandled kernel exception') { throw $s }
            if ($s.Length -ge $after -and $s.Substring($after).Contains($text)) { return $s }
            if ($qemu.HasExited) { throw "QEMU exited: $(Get-Content $errorLog -Raw)" }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'=('screendump "{0}"' -f ("$dir/$tag-timeout.ppm" -replace '\\','/'))}}
        (Qmp @{execute='human-monitor-command'; arguments=@{'command-line'='info registers'}}).return | Set-Content "$dir/$tag-timeout-registers.log"
        throw "Timed out waiting for $text : $s"
    }
    $boot=AwaitText '$ '
    $bootStats=(Qmp @{execute='query-blockstats'}).return
    $bootStats | ConvertTo-Json -Depth 20 | Set-Content "$dir/$tag-boot-blockstats.json"
    if (!$boot.Contains("AHCI IRQ: $ExpectedIrq")) { throw 'Unexpected interrupt mode.' }
    if ($Fault -ne 'none') {
        Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector',[string]$Sector,'--gpt','--fault',$Fault,'--inject')
        $originalHash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
    }
    $keys=@{' '='spc'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; '~'='shift-grave_accent'; "`n"='ret'}
    function Command($command,$expected) {
        $offset=([string](Get-Content $serial -Raw)).Length
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c
            if ($keys.ContainsKey($key)) { $key=$keys[$key] } elseif ($key -cmatch '^[A-Z]$') { $key='shift-'+$key.ToLowerInvariant() }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 5"}}
            Start-Sleep -Milliseconds 20
        }
        $null=AwaitText $expected $offset; if ($command -ne 'exit') { $null=AwaitText '$ ' $offset }
    }
    function VerifyReadOnly {
        $stats=(Qmp @{execute='query-blockstats'}).return
        $stats | ConvertTo-Json -Depth 20 | Set-Content "$dir/$tag-blockstats.json"
        $diskStats=@($stats | Where-Object { $_.device -match '^disk[0-9]+$|^bootmedia$' })
        $expected=$(if ($NoDisk) { 0 } else { 1+[int]$MultipleDisks.IsPresent+[int]$MixedNvme.IsPresent })+[int]$RawUefi.IsPresent
        if ($diskStats.Count -ne $expected) { throw 'Missing QEMU disk accounting.' }
        foreach ($disk in $diskStats) {
            $baseline=$bootStats | Where-Object { $_.device -eq $disk.device }
            if ($disk.stats.wr_operations -ne 0 -or $disk.stats.wr_bytes -ne 0) { throw 'Boot path issued disk writes; image cannot satisfy read-only physical testing.' }
            if ($disk.stats.wr_operations -ne $baseline.stats.wr_operations -or $disk.stats.wr_bytes -ne $baseline.stats.wr_bytes) { throw 'Storage/VFS shell operations issued disk writes.' }
        }
        $traceLines=@(Get-Content -LiteralPath $trace)
        $lastReset=-1
        for ($i=0;$i -lt $traceLines.Count;++$i) { if ($traceLines[$i] -match '^ahci_reset ') { $lastReset=$i } }
        if ($lastReset -lt 0) { throw 'Missing HBA ownership reset trace.' }
        $identifyCount=0; $readCount=0
        for ($i=$lastReset+1;$i -lt $traceLines.Count;++$i) {
            if ($traceLines[$i] -match '^ide_bus_exec_cmd .*cmd 0x([0-9a-f]+)') {
                switch ($Matches[1]) {
                    'ec' { ++$identifyCount }
                    '25' { ++$readCount }
                    default { throw "Non-read-only ATA opcode after HBA ownership reset: $($traceLines[$i])" }
                }
            }
        }
        $sataExpected=if ($NoDisk) { 0 } else { 1+[int]$MultipleDisks.IsPresent }
        if ($identifyCount -ne $sataExpected -or (!$NoDisk -and !$readCount)) { throw 'Missing production IDENTIFY/read command trace.' }
        @{status='PASS';identifyCommands=$identifyCount;readDmaExtCommands=$readCount;
          otherAtaCommandsAfterOwnership=0;diskWriteDelta=0;wholeBootDiskWrites=0;bootDiskStats=$bootStats} | ConvertTo-Json -Depth 20 | Set-Content "$dir/$tag-readonly-proof.json"
        if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $originalHash) { throw 'Read-only fixture changed.' }
    }
    $beforeDiagnostic=(Qmp @{execute='query-blockstats'}).return
    Command 'storage ahci' 'AHCI cached diagnostics complete.'
    Command 'storage ahci' 'AHCI cached diagnostics complete.'
    $afterDiagnostic=(Qmp @{execute='query-blockstats'}).return
    foreach ($disk in @($afterDiagnostic | Where-Object { $_.device -match '^disk[0-9]+$' })) {
        $before=$beforeDiagnostic | Where-Object { $_.device -eq $disk.device }
        foreach ($counter in @('rd_operations','wr_operations','rd_bytes','wr_bytes','flush_operations')) {
            if ($disk.stats.$counter -ne $before.stats.$counter) { throw "Cached AHCI diagnostic issued disk I/O: $counter" }
        }
    }
    $diagnostics=Get-Content $serial -Raw
    if (!$diagnostics.Contains('Port 5') -or !$diagnostics.Contains('COMRESET: NOT ATTEMPTED')) { throw 'Missing implemented absent-port diagnostics.' }
    if (!$NoDisk -and (!$diagnostics.Contains('IDENTIFY submitted: YES; completion: OK') -or !$diagnostics.Contains('published read-only SATA block device'))) { throw 'Missing successful cached IDENTIFY evidence.' }
    if ($NoDisk -or $EmptyDisk) {
        Command 'storage' ('GPT partitions: '+[int]$RawUefi.IsPresent)
        Command 'storage readtest' $(if ($NoDisk -and !$RawUefi) { 'READ TEST FAIL: no registered root block device' } elseif ($NoDisk) { 'READ TEST PASS: usb0' } else { 'READ TEST PASS: sata0' })
        Command 'cat /etc/seyrix-release' 'Seyrix'
        Command 'exit' 'Phase5C interactive session recovered.'
        VerifyReadOnly
        Write-Host "PASS: Phase7C1 ordinary AHCI $tag media handling and read-only physical acceptance rehearsal."
        return
    }
    Command 'storage' ('GPT partitions: '+(1+[int]$MultipleDisks.IsPresent+[int]$MixedNvme.IsPresent+[int]$RawUefi.IsPresent))
    Command 'storage readtest' 'READ TEST PASS'
    if ($MultipleDisks) { Command 'mount sata1p1 /' 'Mounted FAT32 read-only.'; Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'; Command 'umount' 'Initramfs root restored.' }
    if ($MixedNvme) { Command 'mount nvme0n1p1 /' 'Mounted FAT32 read-only.'; Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'; Command 'umount' 'Initramfs root restored.' }
    Command 'mount sata0 /' 'Mount failed:'
    Command 'cat /etc/seyrix-release' 'Seyrix'
    if ($Fault -eq 'root-loop') {
        Command 'mount sata0p1 /' 'Mount failed:'
        Command 'cat /etc/seyrix-release' 'Seyrix'
        Command 'exit' 'Phase5C interactive session recovered.'
        VerifyReadOnly
        Write-Host "PASS: Phase7C1 AHCI/SATA corrupt root chain mount rejection and exact lifecycle recovery $tag."
        return
    }
    Command 'mount sata0p1 /' 'Mounted FAT32 read-only.'
    if ($Fault -eq 'premature') {
        Command 'cat /tests/large.bin' 'Cannot open file.'
        Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
        Command 'umount' 'Initramfs root restored.'
        Command 'exit' 'Phase5C interactive session recovered.'
        VerifyReadOnly
        Write-Host "PASS: Phase7C1 AHCI/SATA corrupt file chain rejection and exact lifecycle recovery $tag."
        return
    }
    Command 'ls /' 'TAIL.TXT'
    Command 'ls /system' 'VERSION.TXT'
    Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'cat /system/version.txt' 'Seyrix Phase 7B read-only VFS'
    Command 'stat /hello.txt' "/hello.txt file bytes: $($manifest.'/hello.txt'.size)"
    $large=$manifest.'/tests/large.bin'
    Command 'checksum /tests/large.bin' "FNV1a64 $($large.fnv1a64) bytes $($large.size)"
    Command 'cat //system/../hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'cat /initramfs/etc/seyrix-release' 'Seyrix'
    Command '/initramfs/bin/fatfiletest' 'PASS: FAT32 native descriptors, offsets, EOF, usercopy, read-only rejection and leaked-exit probe.'
    Command 'umount' 'Initramfs root restored.'
    Command 'mount sata0p1 /' 'Mounted FAT32 read-only.'
    Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'umount' 'Initramfs root restored.'
    Command 'filetest' 'Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed'
    Command 'exit' 'Phase5C interactive session recovered.'
    VerifyReadOnly
    $final=Get-Content $serial -Raw
    if ($final -notmatch 'Phase5C open handles final: 0x0000000000000000' -or $final -notmatch 'Phase5C process slots final: 0x0000000000000000') { throw 'Filesystem lifecycle accounting failed.' }
    Write-Host "PASS: Phase7C1 normal shell AHCI/SATA/GPT/FAT32/VFS $tag, ls/cat/stat/checksum, failed mount recovery, remount and zero disk writes."
} finally { $client.Dispose(); if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }
