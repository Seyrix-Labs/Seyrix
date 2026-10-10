param([int]$MemoryMiB=128, [switch]$NoSerial, [switch]$XhciMsi)
. "$PSScriptRoot/../scripts/Common.ps1"
$serial="$script:Build/phase5c-$MemoryMiB-serial.log"
if ($XhciMsi) { $serial="$script:Build/phase6a-ps2-lapic-serial.log" }
$serialOption=('-serial "file:{0}"' -f $serial)
if ($NoSerial) { $serialOption='-serial none'; $serial="$script:Build/phase5c-no-serial.log" }
if (Test-Path $serial) { Remove-Item -LiteralPath $serial -Force }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$qemuArguments=@('-machine q35','-accel tcg',"-m ${MemoryMiB}M",'-smp 1',('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d','-display none',$serialOption,'-no-reboot','-no-shutdown',"-qmp tcp:127.0.0.1:${port},server=on,wait=off")
if ($XhciMsi) { $qemuArguments+=@('-device qemu-xhci,id=xhci,msi=on,msix=on') }
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $qemuArguments -WindowStyle Hidden -PassThru
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) {
        try { $client.Connect('127.0.0.1',$port) } catch { if ([DateTime]::UtcNow -gt $deadline) { throw }; Start-Sleep -Milliseconds 100 }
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
        throw "Timed out waiting for $text"
    }
    if (!$NoSerial) { AwaitText '$ ' } else { Start-Sleep -Seconds 3 }
    if ($XhciMsi) {
        $bootText=Get-Content -LiteralPath $serial -Raw
        if (!$bootText.Contains('USB IRQ: using MSI-X vector') -or !$bootText.Contains('USB IRQ: LAPIC') -or
            !$bootText.Contains('controller running, message interrupts enabled')) { throw 'PS/2 compatibility did not initialize LAPIC/MSI-X.' }
    }
    $keys=@{' '='spc'; "`b"='backspace'; "`t"='tab'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; "`n"='ret'}
    function TypeCommand($command) {
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c
            if ($keys.ContainsKey($key)) { $key=$keys[$key] } elseif ($key -cmatch '^[A-Z]$') { $key='shift-'+$key.ToLowerInvariant() }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 5"}}
            Start-Sleep -Milliseconds 20
        }
        Start-Sleep -Milliseconds 150
    }
    function CheckPixel($path,$x,$y,$value) {
        $bytes=[IO.File]::ReadAllBytes($path)
        $header=[Text.Encoding]::ASCII.GetString($bytes,0,[Math]::Min(100,$bytes.Length))
        if ($header -notmatch '\AP6\s+(\d+)\s+(\d+)\s+255\s') { throw 'Invalid framebuffer capture.' }
        $width=[int]$Matches[1]; $height=[int]$Matches[2]; $start=$Matches[0].Length
        if ($x -ge $width -or $y -ge $height) { throw 'Framebuffer too small.' }
        $at=$start+3*($y*$width+$x)
        if ($bytes[$at] -ne $value -or $bytes[$at+1] -ne $value -or $bytes[$at+2] -ne $value) { throw "Framebuffer pixel mismatch at $x,$y" }
    }
    function Capture($suffix) {
        $path="$script:Build/phase5c-$MemoryMiB-$suffix.ppm"
        $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'=('screendump "{0}"' -f ($path -replace '\\','/'))}}
        return $path
    }
    $idle=''
    for ($attempt=0;$attempt -lt 50;++$attempt) {
        $reply=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'='info registers'}}
        $idle=[string]$reply.return
        if ($idle -match 'HLT=1' -and $idle -match 'CPL=0') { break }
        Start-Sleep -Milliseconds 50
    }
    if ($idle -notmatch 'HLT=1' -or $idle -notmatch 'CPL=0') { throw 'Waiting shell did not allow idle HLT.' }
    Set-Content -LiteralPath "$script:Build/phase5c-$MemoryMiB-idle-registers.log" -Value $idle
    $welcome=Capture 'welcome'
    if ($XhciMsi) {
        # USB diagnostics intentionally precede welcome; prove PS/2 clear/input
        # and rendering without assuming the legacy-only welcome coordinates.
        TypeCommand 'clear'
        $cleared=Capture 'lapic-clear'
        CheckPixel $cleared 4 0 230; CheckPixel $cleared 0 96 0
    } else {
        CheckPixel $welcome 0 0 0; CheckPixel $welcome 2 0 230; CheckPixel $welcome 4 80 230
    }
    if ($NoSerial) {
        TypeCommand 'hello'
        $output=Capture 'no-serial-hello'
        CheckPixel $output 0 96 230; CheckPixel $output 4 96 0
        TypeCommand 'clear'
        $cleared=Capture 'no-serial-clear'
        CheckPixel $cleared 4 0 230; CheckPixel $cleared 0 96 0
        Write-Host 'PASS: framebuffer shell, hello stdout and clear with COM1 absent.'
        return
    }
    TypeCommand 'help'; AwaitText 'help clear echo pwd ls cat info stat checksum mount umount exit; hello filetest'
    TypeCommand 'ls /'; AwaitText 'etc/'
    TypeCommand 'cat /etc/seyrix-release'; AwaitText 'Seyrix Phase 5B'
    TypeCommand 'info /etc/seyrix-release'; AwaitText '/etc/seyrix-release file bytes: 16'
    TypeCommand 'pwd'; AwaitText "/`r`n"
    TypeCommand 'echo hello seyrix'; AwaitText "hello seyrix`r`n"
    TypeCommand 'hello'; AwaitText 'Hello from Seyrix userspace'
    TypeCommand 'filetest'; AwaitText 'Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed'
    TypeCommand 'ttytest'; AwaitText 'stdin blocking test ready'
    Start-Sleep -Milliseconds 300
    TypeCommand 'ok'; AwaitText 'Phase5C native negative tests passed'
    TypeCommand ''
    TypeCommand "`b`b"
    TypeCommand 'echo /-_.'; AwaitText "/-_.`r`n"
    TypeCommand 'echo 123'; AwaitText "123`r`n"
    TypeCommand 'echo   repeated   spaces'; AwaitText "repeated spaces`r`n"
    TypeCommand "echo az`bZ"; AwaitText "aZ`r`n"
    TypeCommand ('echo ' + ('x' * 250)); AwaitText (('x' * 250) + "`r`n")
    TypeCommand ('echo ' + ('y' * 251)); AwaitText 'Input line too long; discarded.'
    TypeCommand ('echo ' + ('a ' * 16)); AwaitText 'Too many arguments.'
    TypeCommand 'clear'
    $cleared=Capture 'clear'
    CheckPixel $cleared 4 0 230; CheckPixel $cleared 0 96 0
    TypeCommand 'unknown'; AwaitText 'Unknown command or executable unavailable.'
    for ($i=0;$i -lt 20;++$i) { TypeCommand 'hello' }
    TypeCommand 'exit'; AwaitText 'Phase5C interactive session recovered.'
    $s=[string](Get-Content -LiteralPath $serial -Raw)
    foreach ($line in @('hello seyrix','repeated spaces','aZ','123','/-_.','/',('x' * 250),'stdout verified','stderr verified','cross-page')) {
        if ([regex]::Matches($s,'(?m)^'+[regex]::Escape($line)+'\r?$').Count -ne 1) {
            throw "Missing independent command output line: $line"
        }
    }
    $counts=@{}
    foreach ($name in @('PMM baseline','PMM final','open handles final','keyboard IRQs','timer ticks','shell status','stdin blocks','stdin blocked ticks','process slots final','thread slots final','processes created','processes terminated','processes reaped','completed waits','user faults','invariant failures','user IRQs while stdin blocked')) {
        if ($s -notmatch ('Phase5C '+$name+': 0x([0-9a-f]+)')) { throw "Missing measured $name" }
        $counts[$name]=[Convert]::ToUInt64($Matches[1],16)
    }
    if ($counts['PMM baseline'] -ne $counts['PMM final'] -or $counts['open handles final'] -or $counts['shell status'] -or $counts['keyboard IRQs'] -lt 100 -or $counts['timer ticks'] -lt 100) { throw 'Interactive counts failed.' }
    if ($s -notmatch 'Phase5C exhausted children: ([0-9]+)') { throw 'Missing process exhaustion measurement.' }
    $children=[int]$Matches[1]
    $expectedThreads=if ($XhciMsi) {4} else {3}
    if ($counts['stdin blocks'] -lt 20 -or $counts['stdin blocked ticks'] -lt 100 -or $counts['process slots final'] -or $counts['thread slots final'] -ne $expectedThreads -or $counts['processes created'] -ne $counts['processes reaped'] -or $counts['processes created'] -ne $counts['processes terminated'] -or $counts['user faults'] -ne 1 -or $counts['invariant failures'] -or $counts['user IRQs while stdin blocked'] -lt 1) { throw 'Scheduler/process recovery failed.' }
    if ($XhciMsi) {
        $resident=0L
        foreach ($m in [regex]::Matches($s,'Phase6A resident (?:DMA pages|MMIO page-table pages|USB worker pages): 0x([0-9a-f]+)')) { $resident += [Convert]::ToInt64($m.Groups[1].Value,16) }
        if ($s -notmatch 'Phase6A PMM before USB: 0x([0-9a-f]+)') { throw 'Missing xHCI pre-allocation accounting.' }
        $before=[Convert]::ToInt64($Matches[1],16)
        if ($s -notmatch 'Phase6A PMM after USB: 0x([0-9a-f]+)' -or $before-[Convert]::ToInt64($Matches[1],16) -ne $resident) { throw 'Unaccounted USB worker/controller pages.' }
    }
    if ([regex]::Matches($s,'Hello from Seyrix userspace').Count -ne (52+$children)) { throw 'Repeated hello execution count failed.' }
    Write-Host "PASS: keyboard-driven Ring3 shell session at $MemoryMiB MiB with exact PMM recovery."
} finally {
    $client.Dispose()
    if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }
    $qemu.Dispose()
}
