param([ValidateSet(64,128,256)][int]$MemoryMiB=128, [ValidatePattern('^phase8e(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8e')
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/$EvidenceName"
New-Item -ItemType Directory -Force $directory | Out-Null
$serial="$directory/ram-$MemoryMiB-serial.log"
if (Test-Path $serial) { Remove-Item -LiteralPath $serial -Force }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$arguments=@('-machine q35','-accel tcg',"-m ${MemoryMiB}M",'-smp 1',('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d','-display none',('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',"-qmp tcp:127.0.0.1:${port},server=on,wait=off")
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardError "$directory/ram-$MemoryMiB-stderr.log" -RedirectStandardOutput "$directory/ram-$MemoryMiB-stdout.log"
$client=[Net.Sockets.TcpClient]::new()
$result=@{status='RUNNING';ramMiB=$MemoryMiB;command=$arguments;pid=$qemu.Id;cpuCount=1;acceleration='tcg'}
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
    function SerialText { if (Test-Path $serial) { return [string](Get-Content -LiteralPath $serial -Raw) }; return '' }
    function AwaitText($text,$count=1) {
        $until=[DateTime]::UtcNow.AddSeconds(30)
        do {
            $s=SerialText
            if ($s -match 'PANIC|Unhandled kernel exception') { throw $s }
            if ([regex]::Matches($s,[regex]::Escape($text)).Count -ge $count) { return }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Timed out waiting for $text ($count)"
    }
    $keys=@{' '='spc'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; "`n"='ret'}
    function TypeCommand($command) {
        $prompts=[regex]::Matches((SerialText),'\$ ').Count
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c
            if ($keys.ContainsKey($key)) { $key=$keys[$key] } elseif ($key -cmatch '^[A-Z]$') { $key='shift-'+$key.ToLowerInvariant() }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 5"}}
            Start-Sleep -Milliseconds 20
        }
        if ($command -ne 'exit') { AwaitText '$ ' ($prompts+1) }
    }
    AwaitText '$ '
    TypeCommand 'nativehello alpha beta'
    AwaitText "argc=3`r`n"; AwaitText "argv=nativehello`r`n"; AwaitText "argv=alpha`r`n"; AwaitText "argv=beta`r`n"
    AwaitText 'Phase8E VFS runtime read and close verified'
    TypeCommand ('/bin/nativehello '+(('x ' * 14)+'last'))
    AwaitText "argc=16`r`n"; AwaitText "argv=/bin/nativehello`r`n"; AwaitText "argv=last`r`n"
    TypeCommand 'nativehello status'; AwaitText 'Child status: 23'
    TypeCommand 'nativehello fault'; AwaitText 'Child status: 134'
    TypeCommand '/bin/missing'; AwaitText 'Launch error: -2'
    TypeCommand '/bin/badelf'; AwaitText 'Launch error: -8'
    TypeCommand '/test/noexec'; AwaitText 'Launch error: -13'
    for ($i=0;$i -lt 20;++$i) { TypeCommand 'nativehello repeat' }
    TypeCommand 'exit'; AwaitText 'Phase5C interactive session recovered.'
    $s=SerialText; $counts=@{}
    foreach ($name in @('PMM baseline','PMM final','open handles final','shell status','process slots final','thread slots final','processes created','processes terminated','processes reaped','completed waits','user faults','invariant failures')) {
        if ($s -notmatch ('Phase5C '+$name+': 0x([0-9a-f]+)')) { throw "Missing $name" }
        $counts[$name]=[Convert]::ToUInt64($Matches[1],16)
    }
    if ($counts['PMM baseline'] -ne $counts['PMM final'] -or $counts['open handles final'] -or $counts['process slots final'] -or $counts['thread slots final'] -ne 3 -or $counts['shell status'] -or $counts['invariant failures']) { throw 'Native application resource recovery failed.' }
    if ($counts['processes created'] -ne 466 -or $counts['processes reaped'] -ne 466 -or $counts['processes terminated'] -ne 466 -or $counts['completed waits'] -ne 24 -or $counts['user faults'] -ne 1) { throw 'Native lifecycle counts differ.' }
    foreach ($pair in @(@('Phase8E native hello: BSS and writable data verified',24),@('Phase8E argument bounds and invalid pointer rejection verified',22),@('Phase8E failed-load process slots recovered while parent alive',22),@('Phase8E VFS runtime read and close verified',22))) {
        if ([regex]::Matches($s,[regex]::Escape($pair[0])).Count -ne $pair[1]) { throw "Unexpected marker count: $($pair[0])" }
    }
    $registers=Qmp @{execute='human-monitor-command';arguments=@{'command-line'='info registers'}}
    $registers.return | Set-Content "$directory/ram-$MemoryMiB-registers.log"
    $result.status='PASS'; $result.counts=$counts
    Write-Host "PASS: Phase8E VFS/Ring3/arguments/exit/fault/permission/repeated execution and exact PMM recovery at $MemoryMiB MiB."
} catch { $result.status='FAIL'; $result.error=$_.Exception.Message; throw }
finally {
    $client.Dispose()
    if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }
    $qemu.WaitForExit(); $result.qemuHostExit=$qemu.ExitCode
    $result | ConvertTo-Json -Depth 8 | Set-Content "$directory/ram-$MemoryMiB-result.json"
    $qemu.Dispose()
}
