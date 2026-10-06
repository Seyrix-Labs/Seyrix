param([switch]$DualController, [switch]$PollExpected, [ValidateSet('INTx','MSI','MSIX','Both')][string]$IrqMode='INTx', [int]$MemoryMiB=128, [switch]$Uefi, [switch]$Trace, [switch]$UsbDisk,
    [ValidateSet(1,2)][int]$UsbVersion=2)
. "$PSScriptRoot/../scripts/Common.ps1"
$tag=[string]$MemoryMiB
if ($IrqMode -ne 'INTx') { $tag+='-'+$IrqMode }
if ($DualController) { $tag+='-dual' }
if ($PollExpected) { $tag+='-poll' }
if ($Uefi) { $tag+='-uefi' }
if ($UsbDisk) { $tag+='-usbdisk' }
if ($UsbVersion -eq 1) { $tag+='-fullspeed' }
$serial="$script:Build/phase6a-usb-$tag-serial.log"
$qemuLog="$script:Build/phase6a-usb-$tag-qemu.log"
if (Test-Path $serial) { Remove-Item -LiteralPath $serial -Force }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$boot=@(('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d')
if ($UsbDisk) {
    if (!(Test-Path -LiteralPath "$script:Build/seyrix-usb.img")) { throw 'Create the raw USB image first.' }
    $Uefi=$true
    $boot=@(('-drive if=none,id=bootusb,format=raw,snapshot=on,file="{0}"' -f "$script:Build/seyrix-usb.img"),
        '-device usb-storage,drive=bootusb,bus=xhci.0,port=2','-boot c')
}
$arguments=@('-machine q35,i8042=off','-accel tcg',"-m ${MemoryMiB}M",'-smp 1',
    '-display none',
    ('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',
    ('-device qemu-xhci,id=xhci,msi='+$(if ($IrqMode -in @('MSI','Both')) {'on'} else {'off'})+',msix='+$(if ($IrqMode -in @('MSIX','Both')) {'on'} else {'off'})),"-device usb-kbd,id=usbkeys,bus=xhci.0,usb_version=$UsbVersion",
    "-qmp tcp:127.0.0.1:${port},server=on,wait=off")+$boot
if ($DualController) { $arguments+=@('-device qemu-xhci,id=xhci2,msi=on,msix=on') }
if ($Uefi) {
    $firmware=Get-UefiFirmware
    $vars="$script:Build/phase6a-vars.fd"
    Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"',
        '-drive if=pflash,format=raw,file="'+$vars+'"')
}
if ($Trace) { $arguments+=('-trace "enable=usb_xhci_*,file={0}"' -f "$script:Build/phase6a-xhci-trace.log") }
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $qemuLog -WindowStyle Hidden -PassThru
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) {
        try { $client.Connect('127.0.0.1',$port) } catch {
            if ([DateTime]::UtcNow -gt $deadline -or $qemu.HasExited) { throw }; Start-Sleep -Milliseconds 100
        }
    }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
    $null=$reader.ReadLine()
    function Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
        do { $reply=$reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json) }
        return $reply
    }
    $null=Qmp @{execute='qmp_capabilities'}
    function AwaitText($text) {
        $until=[DateTime]::UtcNow.AddSeconds(30)
        do {
            $s=''; if (Test-Path $serial) { $s=[string](Get-Content -LiteralPath $serial -Raw) }
            if ($s -match 'PANIC|Unhandled kernel exception') { throw $s }
            if ($s -and $s.Contains($text)) { return }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Timed out waiting for $text; evidence: $serial"
    }
    AwaitText 'USB PHASE: HID boot keyboard configured, interrupt IN armed.'
    AwaitText '$ '
    $keys=@{' '='spc'; "`b"='backspace'; "`t"='tab'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; "`n"='ret'}
    function TypeCommand($command) {
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c
            if ($keys.ContainsKey($key)) { $key=$keys[$key] } elseif ($key -cmatch '^[A-Z]$') { $key='shift-'+$key.ToLowerInvariant() }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 30"}}
            Start-Sleep -Milliseconds 60
        }
        Start-Sleep -Milliseconds 150
    }
    TypeCommand 'help'; AwaitText 'help clear echo pwd ls cat info exit; hello filetest'
    TypeCommand 'ls /'; AwaitText 'etc/'
    TypeCommand 'cat /etc/seyrix-release'; AwaitText 'Seyrix Phase 5B'
    TypeCommand 'echo usb works'; AwaitText "usb works`r`n"
    TypeCommand 'hello'; AwaitText 'Hello from Seyrix userspace'
    TypeCommand "echo az`bZ /-_. 123"; AwaitText "aZ /-_. 123`r`n"
    TypeCommand 'ttytest'; AwaitText 'stdin blocking test ready'
    TypeCommand 'ok'; AwaitText 'Phase5C native negative tests passed'
    for ($i=0; $i -lt 20; ++$i) { TypeCommand 'hello' }
    TypeCommand ('echo '+('x'*250)); AwaitText (('x'*250)+"`r`n")
    TypeCommand 'exit'; AwaitText 'Phase5C interactive session recovered.'
    $s=[string](Get-Content -LiteralPath $serial -Raw)
    foreach ($marker in @('PCI xHCI controller found','reset complete, controller ready','DMA rings and contexts installed',
        'controller running','device descriptor validated','configuration selected','HID boot keyboard configured',
        'keyboard input received through IRQ and generic queue')) {
        if (!$s.Contains($marker)) { throw "Missing USB milestone $marker" }
    }
    $route = @{INTx='USB IRQ: using INTx'; MSI='USB IRQ: using MSI vector'; MSIX='USB IRQ: using MSI-X vector'; Both='USB IRQ: using MSI-X vector'}
    if ($DualController) {
        $vectors=@([regex]::Matches($s,'USB IRQ: using MSI-X vector ([0-9A-F]{2})') | ForEach-Object { $_.Groups[1].Value })
        if ($vectors.Count -ne 2 -or $vectors[0] -eq $vectors[1]) { throw 'Two controllers did not get distinct MSI-X vectors.' }
    }
    if (!$s.Contains($route[$IrqMode])) { throw "Wrong interrupt route for $IrqMode" }
    if (!$PollExpected -and $s -notmatch 'Phase6A polled events: 0x0+\b') { throw 'Normal image used polling completions.' }
    if ($PollExpected -and ($s -notmatch 'Phase6A polled events: 0x0*[1-9a-f][0-9a-f]*' -or !$s.Contains('polling window ended'))) { throw 'Polling diagnostic did not prove DMA completions.' }
    if ($IrqMode -ne 'INTx' -and !$s.Contains('USB IRQ: LAPIC')) { throw 'Missing LAPIC setup.' }
    foreach ($line in @('usb works','aZ /-_. 123',('x'*250))) {
        if ([regex]::Matches($s,'(?m)^'+[regex]::Escape($line)+'\r?$').Count -ne 1) { throw "Missing independent USB command output: $line" }
    }
    $counts=@{}
    foreach ($name in @('PMM baseline','PMM final','keyboard IRQs','keyboard dropped','invariant failures','shell status','open handles final','stdin blocks','process slots final')) {
        if ($s -notmatch ('Phase5C '+$name+': 0x([0-9a-f]+)')) { throw "Missing measured $name" }
        $counts[$name]=[Convert]::ToUInt64($Matches[1],16)
    }
    if ($counts['PMM baseline'] -ne $counts['PMM final'] -or $counts['keyboard IRQs'] -or $counts['keyboard dropped'] -or
        $counts['invariant failures'] -or $counts['shell status'] -or $counts['open handles final'] -or
        $counts['process slots final'] -or $counts['stdin blocks'] -lt 20) { throw 'USB lifecycle/PS2 isolation failed.' }
    foreach ($name in @('xHCI ISR calls','polled events','USB IRQs','HID reports','USB errors','resident DMA pages','resident MMIO page-table pages','PMM before USB','PMM after USB')) {
        if ($s -notmatch ('Phase6A '+$name+': 0x([0-9a-f]+)')) { throw "Missing USB measured $name" }
        $counts[$name]=[Convert]::ToUInt64($Matches[1],16)
    }
    if ($counts['USB IRQs'] -lt 100 -or $counts['HID reports'] -lt 500 -or $counts['USB errors'] -or $counts['resident DMA pages'] -ne 10) { throw 'USB IRQ/DMA/report counts failed.' }
    $residentTotal=0L
    foreach ($m in [regex]::Matches($s,'Phase6A resident (?:DMA pages|MMIO page-table pages): 0x([0-9a-f]+)')) { $residentTotal += [Convert]::ToInt64($m.Groups[1].Value,16) }
    if ($counts['PMM before USB']-$counts['PMM after USB'] -ne $residentTotal) { throw 'Unaccounted USB initialization PMM consumption.' }
    New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
    $counts | ConvertTo-Json | Set-Content -LiteralPath "$script:Build/verification/phase6a-usb-$tag-counts.json"
    Copy-Item -LiteralPath $serial -Destination "$script:Build/verification/phase6a-usb-$tag-serial.log" -Force
    Write-Host "PASS: USB-only $IrqMode Ring3 shell at $MemoryMiB MiB (i8042 physically absent from VM); exact PMM recovery."
} finally {
    $client.Dispose()
    if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }
    $qemu.Dispose()
}
