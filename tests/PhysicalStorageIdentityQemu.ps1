. "$PSScriptRoot/../scripts/Common.ps1"
$artifact=Join-Path $script:Build 'physical-storage-identity/seyrix-storage-identity-uefi.img'
$map=Get-Content -LiteralPath (Join-Path $script:Build 'physical-storage-identity/kernel.map') -Raw
if ($map -match '\b(block_write|block_flush|block_set_writable|write_blocks|flush_blocks|storage_write_scratch|nvme_init|virtio_block_init|usb_init)\b') { throw 'Writable/backend symbol in identity artifact.' }
$dir=Join-Path $script:Build 'verification/physical-storage-identity'; New-Item -ItemType Directory -Force -Path $dir | Out-Null
$qemu=Get-Qemu; $img=Join-Path (Split-Path $qemu) 'qemu-img.exe'
$patriot=Join-Path $dir 'patriot.qcow2'; $toshiba=Join-Path $dir 'toshiba.qcow2'
Invoke-Tool $img @('create','-f','qcow2',$patriot,[string](468862128L*512L)); Invoke-Tool $img @('create','-f','qcow2',$toshiba,'4194304')
$before=@((Get-FileHash -LiteralPath $patriot).Hash,(Get-FileHash -LiteralPath $toshiba).Hash)
$firmware=Get-UefiFirmware; $vars=Join-Path $dir 'vars.fd'; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
$serial=Join-Path $dir 'serial.log'; if (Test-Path -LiteralPath $serial) {Remove-Item -LiteralPath $serial}
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$args=@('-machine q35','-accel tcg','-m 512M','-display none','-monitor none','-no-reboot','-no-shutdown',"-qmp tcp:127.0.0.1:$port,server=on,wait=off",
    "-serial `"file:$serial`"","-drive if=pflash,format=raw,readonly=on,file=`"$($firmware.Code)`"","-drive if=pflash,format=raw,file=`"$vars`"",
    '-device qemu-xhci,id=bootusb',"-drive if=none,id=boot,format=raw,readonly=on,file=`"$artifact`"",'-device usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
    "-drive if=none,id=toshiba,format=qcow2,file=`"$toshiba`"",'-device "ide-hd,drive=toshiba,bus=ide.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED"',
    "-drive if=none,id=patriot,format=qcow2,file=`"$patriot`"",'-device "ide-hd,drive=patriot,bus=ide.1,model=Patriot Burst,serial=EXACT-PATRIOT-SERIAL,wwn=0x500123456789abcd"',
    "-drive if=none,id=windows,format=qcow2,readonly=on,file=`"$toshiba`"",'-device nvme,drive=windows,serial=WINDOWS-PROTECTED')
$process=Start-Process -FilePath $qemu -ArgumentList $args -RedirectStandardError (Join-Path $dir 'qemu.log') -WindowStyle Hidden -PassThru
$client=$null
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(45)
    do {
        $output=if (Test-Path -LiteralPath $serial) {''+(Get-Content -LiteralPath $serial -Raw)} else {''}
        if ($output.Contains('IDENTITY REPORT COMPLETE -- NO WRITE OR FLUSH COMMANDS')) {break}
        if ($output -match 'PANIC|Unhandled kernel exception' -or $process.HasExited -or [DateTime]::UtcNow -gt $deadline) {throw "Identity boot failed: $output"}
        Start-Sleep -Milliseconds 100
    } while ($true)
    foreach ($expected in @('Device: sata0','Model: [TOSHIBA HDWD120]','Serial: [TOSHIBA-PROTECTED]','WWN: NOT ADVERTISED','Device: sata1','Model: [Patriot Burst]','Serial: [EXACT-PATRIOT-SERIAL]','WWN: 0x500123456789abcd','Sector count: 468862128','Logical sector size: 512','AHCI controller: 0000:00:1f.2','AHCI port: 0','AHCI port: 1')) {if (!$output.Contains($expected)) {throw "Missing exact identity field: $expected"}}
    $client=[Net.Sockets.TcpClient]::new('127.0.0.1',$port); $stream=$client.GetStream(); $stream.ReadTimeout=5000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $null=$reader.ReadLine()
    foreach ($command in @('qmp_capabilities','query-blockstats')) {
        $writer.WriteLine((@{execute=$command}|ConvertTo-Json -Compress)); $writer.Flush()
        do {$reply=$reader.ReadLine()|ConvertFrom-Json} while (!$reply.PSObject.Properties['return'] -and !$reply.PSObject.Properties['error'])
        if ($reply.PSObject.Properties['error']) {throw 'QMP failed'}
    }
    foreach ($entry in $reply.return) {if ($entry.device -in @('patriot','toshiba','windows','boot') -and ($entry.stats.wr_bytes -ne 0 -or $entry.stats.wr_operations -ne 0 -or $entry.stats.flush_operations -ne 0)) {throw "Identity mode issued write/flush: $($entry.device)"}}
    $reply.return|ConvertTo-Json -Depth 8|Set-Content (Join-Path $dir 'blockstats.json')
} finally {if ($client) {$client.Dispose()}; if (!$process.HasExited) {Stop-Process -Id $process.Id -Force}; $process.WaitForExit()}
if ((Get-FileHash -LiteralPath $patriot).Hash -ne $before[0] -or (Get-FileHash -LiteralPath $toshiba).Hash -ne $before[1]) {throw 'Identity fixture hash changed'}
Write-Host 'PASS: identity UEFI artifact, all ATA identity fields, no writable symbols, zero write/flush commands, unchanged fixture SHA256.'
