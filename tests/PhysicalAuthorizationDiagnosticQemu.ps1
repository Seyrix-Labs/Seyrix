param([Parameter(Mandatory=$true)][string]$ArtifactDirectory,[switch]$DuplicateIdentity)
. "$PSScriptRoot/../scripts/Common.ps1"
$artifact=Join-Path $ArtifactDirectory 'seyrix-phase7d-authorization-diagnostic-uefi.img'
$map=Get-Content -LiteralPath (Join-Path $ArtifactDirectory 'kernel.map') -Raw
if ($map -match '\b(block_write|block_flush|block_set_writable|block_physical_authorize|block_physical_disarm|tty_physical_confirmation|ahci_physical_writetest|write_blocks|flush_blocks|storage_write_scratch|nvme_init|virtio_block_init|usb_init)\b') { throw 'Writable/backend symbol in identity artifact.' }
$dir=Join-Path $ArtifactDirectory $(if ($DuplicateIdentity) {'verification-duplicate'} else {'verification'}); New-Item -ItemType Directory -Force -Path $dir | Out-Null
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
    "-drive if=none,id=patriot,format=qcow2,file=`"$patriot`"",'-device "ide-hd,drive=patriot,bus=ide.4,model=Patriot Burst,serial=7FEE070A0C0800285881,wwn=0"',
    "-drive if=none,id=windows,format=qcow2,readonly=on,file=`"$toshiba`"",'-device nvme,drive=windows,serial=WINDOWS-PROTECTED')
if ($DuplicateIdentity) {
    $duplicate=Join-Path $dir 'duplicate.qcow2'
    Invoke-Tool $img @('create','-f','qcow2',$duplicate,[string](468862128L*512L))
    $duplicateHash=(Get-FileHash -LiteralPath $duplicate).Hash
    $args+=@("-drive if=none,id=duplicate,format=qcow2,file=`"$duplicate`"",'-device "ide-hd,drive=duplicate,bus=ide.1,model=Patriot Burst,serial=7FEE070A0C0800285881,wwn=0"')
}
$process=Start-Process -FilePath $qemu -ArgumentList $args -RedirectStandardError (Join-Path $dir 'qemu.log') -WindowStyle Hidden -PassThru
$client=$null
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(45)
    do {
        $output=if (Test-Path -LiteralPath $serial) {''+(Get-Content -LiteralPath $serial -Raw)} else {''}
        if ($output.Contains('AUTHORIZATION REPORT COMPLETE -- NO WRITE OR FLUSH; HALTED')) {break}
        if ($output -match 'PANIC|Unhandled kernel exception' -or $process.HasExited -or [DateTime]::UtcNow -gt $deadline) {throw "Identity boot failed: $output"}
        Start-Sleep -Milliseconds 100
    } while ($true)
    foreach ($expected in @('Device (display only): sata0','Model: expected [Patriot Burst] observed [TOSHIBA HDWD120] FAIL','Device (display only): sata1','Model: expected [Patriot Burst] observed [Patriot Burst] PASS','Model length: expected [13] observed [13] PASS','Serial: expected [7FEE070A0C0800285881] observed [7FEE070A0C0800285881] PASS','Serial length: expected [20] observed [20] PASS','WWN advertised: expected [no] observed [no] PASS','Sector count: expected [468862128] observed [468862128] PASS','Logical sector size: expected [512] observed [512] PASS','PCI: expected [0000:02:00.1] observed [0000:00:1f.2] FAIL','AHCI port: expected [4] observed [4] PASS','Port failed: expected [no] observed [no] PASS','Controller failed: expected [no] observed [no] PASS','Block registered: expected [yes] observed [yes] PASS','Block offline: expected [no] observed [no] PASS','Block writable: expected [yes] observed [yes] PASS','Block flushable: expected [yes] observed [yes] PASS','FLUSH CACHE EXT: expected [yes] observed [yes] PASS','complete_match = false',('complete_match_count = '+$(if ($DuplicateIdentity) {2} else {1})))) {if (!$output.Contains($expected)) {throw "Missing authorization field: $expected"}}
    if ($output.Contains('Type exactly:') -or $output.Contains('DESTRUCTIVE WRITE TEST')) {throw 'Confirmation/destructive mode entered'}
    $client=[Net.Sockets.TcpClient]::new('127.0.0.1',$port); $stream=$client.GetStream(); $stream.ReadTimeout=5000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $null=$reader.ReadLine()
    foreach ($command in @('qmp_capabilities','query-blockstats')) {
        $writer.WriteLine((@{execute=$command}|ConvertTo-Json -Compress)); $writer.Flush()
        do {$reply=$reader.ReadLine()|ConvertFrom-Json} while (!$reply.PSObject.Properties['return'] -and !$reply.PSObject.Properties['error'])
        if ($reply.PSObject.Properties['error']) {throw 'QMP failed'}
    }
    foreach ($entry in $reply.return) {if ($entry.device -in @('patriot','toshiba','windows','boot','duplicate') -and ($entry.stats.wr_bytes -ne 0 -or $entry.stats.wr_operations -ne 0 -or $entry.stats.flush_operations -ne 0)) {throw "Identity mode issued write/flush: $($entry.device)"}}
    $reply.return|ConvertTo-Json -Depth 8|Set-Content (Join-Path $dir 'blockstats.json')
} finally {if ($client) {$client.Dispose()}; if (!$process.HasExited) {Stop-Process -Id $process.Id -Force}; $process.WaitForExit()}
if ((Get-FileHash -LiteralPath $patriot).Hash -ne $before[0] -or (Get-FileHash -LiteralPath $toshiba).Hash -ne $before[1]) {throw 'Identity fixture hash changed'}
if ($DuplicateIdentity -and (Get-FileHash -LiteralPath $duplicate).Hash -ne $duplicateHash) {throw 'Duplicate fixture changed'}
Write-Host 'PASS: diagnostic raw UEFI boot; real identity passes; exact PCI mismatch exposed; Toshiba excluded; no writable/authorization/confirmation symbols; zero write/flush; unchanged fixture SHA256.'
