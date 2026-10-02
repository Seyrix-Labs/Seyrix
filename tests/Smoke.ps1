param([ValidateRange(1, 120)][int]$TimeoutSeconds = 20, [switch]$PanicTest)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!(Test-Path -LiteralPath "$script:Build/calyx.iso")) { throw 'Create the ISO before testing.' }
$qemu = Get-Qemu
$serial = Join-Path $script:Build 'smoke-serial.log'
$stderr = Join-Path $script:Build 'smoke-qemu.log'
$stdout = Join-Path $script:Build 'smoke-stdout.log'
$registers = Join-Path $script:Build 'smoke-registers.log'
foreach ($file in @($serial, $stderr, $stdout, $registers)) {
    if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file -Force }
}
# Reserve a local ephemeral port briefly. A bind race fails the test, never
# connects the monitor to an external interface.
$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, 0)
$listener.Start()
$port = $listener.LocalEndpoint.Port
$listener.Stop()
$arguments = @('-machine q35', '-accel tcg', '-m 128M', '-smp 1',
    ('-cdrom "{0}"' -f "$script:Build/calyx.iso"), '-boot d', '-display none',
    ('-serial "file:{0}"' -f $serial), '-monitor none', '-no-reboot', '-no-shutdown',
    "-qmp tcp:127.0.0.1:${port},server=on,wait=off")
$process = Start-Process -FilePath $qemu -ArgumentList $arguments -PassThru -WindowStyle Hidden `
    -RedirectStandardError $stderr -RedirectStandardOutput $stdout
$expected = "Calyx Kernel`nArchitecture: x86_64`nKernel initialization started.`nPhase 0 complete; halting CPU.`n"
if ($PanicTest) { $expected = "CALYX PANIC: Phase 0 panic self-test`n" }
$passed = $false
$client = $null
$readerQmp = $null
$writerQmp = $null
function Invoke-Qmp {
    param($Request)
    $writerQmp.WriteLine(($Request | ConvertTo-Json -Depth 4 -Compress))
    $writerQmp.Flush()
    for ($i = 0; $i -lt 20; ++$i) {
        $line = $readerQmp.ReadLine()
        if (!$line) { throw 'QMP monitor disconnected.' }
        $reply = $line | ConvertFrom-Json
        if ($reply.PSObject.Properties.Name -contains 'error') { throw "QMP error: $line" }
        if ($reply.PSObject.Properties.Name -contains 'return') { return $reply.return }
    }
    throw 'No QMP reply received.'
}
try {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    do {
        Start-Sleep -Milliseconds 100
        if (Test-Path -LiteralPath $serial) {
            $stream = [IO.File]::Open($serial, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
            $reader = New-Object IO.StreamReader($stream)
            try { $output = $reader.ReadToEnd().Replace("`r", '') }
            finally { $reader.Dispose() }
            if (!$PanicTest -and $output.Contains('CALYX PANIC:')) { throw "Kernel panicked. See $serial" }
            if ($output.Contains($expected)) { $passed = $true; break }
        }
        $process.Refresh()
        if ($process.HasExited) { throw "QEMU exited before the expected message. See $stderr" }
    } while ([DateTime]::UtcNow -lt $deadline)
    if (!$passed) { throw "Boot smoke test timed out. See $serial and $stderr" }
    # Require the guest to remain alive after reporting completion.
    Start-Sleep -Milliseconds 300
    $process.Refresh()
    if ($process.HasExited) { throw 'QEMU exited unexpectedly after kernel output.' }
    $client = [Net.Sockets.TcpClient]::new()
    $client.Connect([Net.IPAddress]::Loopback, $port)
    $network = $client.GetStream()
    $network.ReadTimeout = 2000
    $network.WriteTimeout = 2000
    $readerQmp = [IO.StreamReader]::new($network)
    $writerQmp = [IO.StreamWriter]::new($network, [Text.UTF8Encoding]::new($false))
    $greeting = $readerQmp.ReadLine() | ConvertFrom-Json
    if (!($greeting.PSObject.Properties.Name -contains 'QMP')) { throw 'Invalid QMP greeting.' }
    $null = Invoke-Qmp @{ execute = 'qmp_capabilities' }
    $state = Invoke-Qmp @{ execute = 'human-monitor-command'; arguments = @{ 'command-line' = 'info registers' } }
    Set-Content -LiteralPath $registers -Value $state -Encoding UTF8
    if ($state -notmatch 'HLT=1') { throw "CPU did not halt. See $registers" }
    if ($state -notmatch '(?:RFL|EFL)=([0-9a-fA-F]+)') { throw 'Missing CPU flags in QEMU response.' }
    $eflags = [Convert]::ToUInt64($Matches[1], 16)
    if ($eflags -band 0x200) { throw 'Maskable interrupts remain enabled at halt.' }
    Write-Host "PASS: expected serial output, CPU halted, interrupts disabled (PanicTest=$PanicTest). Log: $serial"
} finally {
    if ($writerQmp) { $writerQmp.Dispose() }
    if ($readerQmp) { $readerQmp.Dispose() }
    if ($client) { $client.Dispose() }
    $process.Refresh()
    if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
    $process.Dispose()
}
