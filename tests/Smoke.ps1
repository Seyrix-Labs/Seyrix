param([ValidateRange(1, 120)][int]$TimeoutSeconds = 90, [switch]$PanicTest,
    [ValidateSet('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted')]
    [string]$Test = 'Normal', [ValidateRange(64, 4096)][int]$MemoryMiB = 128,
    [switch]$NoVga, [string]$Screenshot = '', [switch]$UsbDisk, [string]$UsbDiskImage='', [switch]$Production,
    [ValidateSet('Any', 'Displayed', 'Unavailable')][string]$Framebuffer = 'Any')
. "$PSScriptRoot/../scripts/Common.ps1"
if ($Production -and ($PanicTest -or $Test -ne 'Normal')) { throw 'Production smoke supports only the normal non-fault image.' }
$image = "$script:Build/seyrix.iso"
if ($UsbDisk -and $UsbDiskImage) { $image = [IO.Path]::GetFullPath($UsbDiskImage) }
elseif ($UsbDisk) { $image = "$script:Build/seyrix-usb.img" }
elseif ($UsbDiskImage) { throw 'UsbDiskImage requires -UsbDisk.' }
if (!(Test-Path -LiteralPath $image)) { throw "Create the boot image before testing: $image" }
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
$arguments = @('-machine q35', '-accel tcg', "-m ${MemoryMiB}M", '-smp 1',
    ('-cdrom "{0}"' -f "$script:Build/seyrix.iso"), '-boot d', '-display none',
    ('-serial "file:{0}"' -f $serial), '-monitor none', '-no-reboot', '-no-shutdown',
    "-qmp tcp:127.0.0.1:${port},server=on,wait=off")
if ($NoVga) { $arguments += '-vga none' }
if ($UsbDisk) {
    $firmware = Get-UefiFirmware
    $variables = "$script:Build/uefi-test-vars.fd"
    if (Test-Path -LiteralPath $variables) {
        if ((Get-Item -LiteralPath $variables).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'UEFI test variables must not be a link.' }
    }
    Copy-Item -LiteralPath $firmware.Vars -Destination $variables -Force
    # Replace the CD/SeaBIOS command entirely. Fresh variables require discovery
    # through EFI/BOOT/BOOTX64.EFI rather than a saved per-disk boot entry.
    # snapshot=on allows guest media writes while preserving the input .img.
    $arguments = @('-machine q35', '-accel tcg', "-m ${MemoryMiB}M", '-smp 1', '-display none',
        ('-drive if=pflash,format=raw,readonly=on,file="{0}"' -f $firmware.Code),
        ('-drive if=pflash,format=raw,file="{0}"' -f $variables),
        ('-drive if=none,id=seyrixusb,format=raw,snapshot=on,file="{0}"' -f $image),
        '-device qemu-xhci,id=xhci', '-device usb-storage,bus=xhci.0,drive=seyrixusb,removable=on,bootindex=1',
        ('-serial "file:{0}"' -f $serial), '-monitor none', '-no-reboot', '-no-shutdown',
        "-qmp tcp:127.0.0.1:${port},server=on,wait=off")
    if ($NoVga) { $arguments += '-vga none' }
    Set-Content -LiteralPath "$script:Build/uefi-qemu-command.txt" -Value (@($qemu) + $arguments) -Encoding UTF8
}
$process = Start-Process -FilePath $qemu -ArgumentList $arguments -PassThru @script:HiddenWindow `
    -RedirectStandardError $stderr -RedirectStandardOutput $stdout
$expected = "Entering kernel idle loop.`n"
if ($Production) { $expected = "Type 'help' for available commands.`n`n$ " }
if ($PanicTest) { $expected = "SEYRIX PANIC: Phase 0 panic self-test`n" }
$faults = @{
    Divide = @('Divide error', '0000000000000000', '0000000000000000')
    InvalidOpcode = @('Invalid opcode', '0000000000000006', '0000000000000000')
    PageFault = @('Page fault', '000000000000000e', '0000000000000002')
    Guard = @('Page fault', '000000000000000e', '0000000000000002')
    StackOverflow = @('Double fault', '0000000000000008', '0000000000000000')
    WriteProtect = @('Page fault', '000000000000000e', '0000000000000003')
    NoExecute = @('Page fault', '000000000000000e', '0000000000000011')
}
if ($faults.ContainsKey($Test)) { $expected = "Unhandled kernel exception; halting CPU.`n" }
if ($Test -eq 'MissingResponse') { $expected = "SEYRIX PANIC: Missing required Limine response`n" }
if ($Test -eq 'MalformedResponse') { $expected = "SEYRIX PANIC: Malformed Limine memory map`n" }
if ($Test -eq 'Unrouted') { $expected = "SEYRIX PANIC: Unrouted interrupt vector`n" }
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
            if (!$PanicTest -and $Test -notin @('MissingResponse', 'MalformedResponse', 'Unrouted') -and $output.Contains('SEYRIX PANIC:')) {
                throw "Kernel panicked. See $serial"
            }
            if ($Test -in @('Normal', 'Memory', 'Timer') -and $output.Contains('SEYRIX EXCEPTION:')) {
                throw "Unexpected exception. See $serial"
            }
            if ($output.Contains($expected)) { $passed = $true; break }
        }
        $process.Refresh()
        if ($process.HasExited) { throw "QEMU exited before the expected message. See $stderr" }
    } while ([DateTime]::UtcNow -lt $deadline)
    if (!$passed) { throw "Boot smoke test timed out. See $serial and $stderr" }
    if ($Framebuffer -eq 'Displayed' -and !$output.Contains("Framebuffer boot message displayed under owned paging.`n")) {
        throw 'Framebuffer was not initialized and drawn under owned CR3.'
    }
    if ($Framebuffer -eq 'Displayed') {
        $last = -1
        foreach ($stage in @('A', 'B', 'C', 'D', 'E')) {
            $next = $output.IndexOf("FB CHECKPOINT $stage`n")
            if ($next -le $last) { throw "Missing or unordered framebuffer checkpoint $stage" }
            $last = $next
        }
    }
    if ($Framebuffer -eq 'Unavailable' -and !$output.Contains("Framebuffer unavailable; serial boot continues.`n")) {
        throw 'Missing framebuffer fallback diagnostic.'
    }
    if (!$PanicTest) {
        $stages = @('Seyrix Kernel', 'Architecture: x86_64', 'Kernel initialization started.',
            'GDT initialized.', 'TSS initialized.', 'IDT initialized.', 'Exception handlers installed.')
        if ($Test -notin @('MissingResponse', 'MalformedResponse')) {
            $stages += @('Memory map validated.', 'Physical memory manager initialized.', 'Paging initialized.',
                'Kernel stack protection initialized.')
            if (!$Production) {
                $stages += @('PASS: PMM allocation/free, isolation, reservations, invalid/double free.',
                    'PASS: VMM map/unmap/query, alias access, remap, permissions, guard absent.')
            }
        }
        $position = 0
        foreach ($stage in $stages) {
            $found = $output.IndexOf($stage + "`n", $position, [StringComparison]::Ordinal)
            if ($found -lt 0) { throw "Missing/out-of-order stage: $stage" }
            $position = $found + $stage.Length
        }
        if ($Test -eq 'Memory' -and !$output.Contains("PASS: PMM exhaustion, usable-only frames, OOM, full recovery.`n")) {
            throw 'Missing PMM exhaustion verification.'
        }
        if ($faults.ContainsKey($Test)) {
            $fault = $faults[$Test]
            foreach ($field in @("SEYRIX EXCEPTION: $($fault[0])", "Vector: 0x$($fault[1])",
                "Error code (CPU or synthetic zero): 0x$($fault[2])")) {
                if (!$output.Contains($field + "`n")) { throw "Incorrect exception diagnostic: $field" }
            }
            foreach ($field in @('RIP', 'CS', 'RFLAGS', 'RSP', 'SS', 'RAX', 'RBX', 'RCX', 'RDX', 'RSI',
                'RDI', 'RBP', 'R8', 'R9', 'R10', 'R11', 'R12', 'R13', 'R14', 'R15')) {
                if ($output -notmatch ("(?m)^${field}: 0x[0-9a-f]{16}$")) { throw "Missing register: $field" }
            }
            if (!$output.Contains("CS: 0x0000000000000008`n") -or
                !$output.Contains("SS: 0x0000000000000010`n")) { throw 'Incorrect exception segment frame.' }
            if ($Test -eq 'Divide' -and (!$output.Contains("RAX: 0x0000000000000001`n") -or
                !$output.Contains("RCX: 0x0000000000000000`n"))) { throw 'Incorrect saved divide registers.' }
            if ($Test -in @('PageFault', 'WriteProtect', 'NoExecute') -and !$output.Contains("CR2: 0xffffffffa0000000`n")) {
                throw 'Incorrect page-fault CR2.'
            }
            if ($Test -eq 'Guard' -and !$output.Contains("CR2: 0xffffffff90000800`n")) { throw 'Incorrect guard-fault CR2.' }
            if ($Test -eq 'StackOverflow' -and !$output.Contains("RSP: 0xffffffff90000020`n")) { throw 'Incorrect saved overflow stack.' }
        }
    }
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
    if ($Screenshot) {
        $null = Invoke-Qmp @{ execute = 'screendump'; arguments = @{ filename = $Screenshot } }
    }
    # A live PIT can wake HLT between serial completion and this QMP sample.
    # Retry only the snapshot, with a hard bound; require the original HLT/IF
    # assertions on the captured idle frame, never accept an active CPU.
    for ($sample=0; $sample -lt 20; ++$sample) {
        $state = Invoke-Qmp @{ execute = 'human-monitor-command'; arguments = @{ 'command-line' = 'info registers' } }
        if ($state -match 'HLT=1') { break }
        Start-Sleep -Milliseconds 50
    }
    Set-Content -LiteralPath $registers -Value $state -Encoding UTF8
    if ($state -notmatch 'HLT=1') { throw "CPU did not halt. See $registers" }
    if ($state -notmatch '(?:RFL|EFL)=([0-9a-fA-F]+)') { throw 'Missing CPU flags in QEMU response.' }
    $eflags = [Convert]::ToUInt64($Matches[1], 16)
    if ($Production) {
        if (!($eflags -band 0x200)) { throw 'IF disabled while the production shell is idle.' }
        foreach ($stage in @('Seyrix Kernel', 'Architecture: x86_64', 'Kernel initialization started.',
            'Phase 1 foundations initialized.', 'Interrupt controller initialized.', 'IRQ subsystem initialized.',
            'Timer initialized.', 'Interrupts enabled.', 'Phase 2 complete.', 'Welcome to Seyrix')) {
            if (!$output.Contains($stage)) { throw "Missing production boot stage: $stage" }
        }
        Write-Host 'PASS: production image reached the idle shell with interrupts enabled.'
        return
    }
    $runningTimer = !$PanicTest -and $Test -in @('Normal', 'Memory', 'Timer')
    if ($runningTimer) {
        if (!($eflags -band 0x200)) { throw 'IF disabled in final idle state.' }
        foreach ($stage in @('Phase 1 foundations initialized.', 'Interrupt controller initialized.',
            'IRQ subsystem initialized.', 'Timer initialized.', 'PASS: IF clear through Phase 2 initialization.',
            'Interrupts enabled.', 'PASS: Interrupt state restore and nested IRQ-safe spinlocks.',
            'PASS: Timer delivery, monotonic time, EOI, HLT wake-up.', 'Phase 2 complete.', 'Entering kernel idle loop.')) {
            $found = $output.IndexOf($stage + "`n", $position, [StringComparison]::Ordinal)
            if ($found -lt 0) { throw "Missing/out-of-order Phase 2 stage: $stage" }
            $position = $found + $stage.Length
        }
        foreach ($stage in @('PASS: IRQ ownership, registration/removal, dispatch, vectors, masks, cascade.',
            'PASS: Timer exclusive ownership, shutdown/restart, unused IRQ masking.',
            'PASS: Hardware timer masking suppresses delivery with IF set.')) {
            if (!$output.Contains($stage + "`n")) { throw "Missing IRQ verification: $stage" }
        }
        if ($output -notmatch 'Timer ticks: 0x([0-9a-f]+)' -or [Convert]::ToUInt64($Matches[1], 16) -lt 100) {
            throw 'Timer did not advance by 100 ticks.'
        }
        if ($output -notmatch 'Kernel time ns: 0x([0-9a-f]+)' -or [Convert]::ToUInt64($Matches[1], 16) -lt 1000000000) {
            throw 'Kernel time did not advance by one second.'
        }
        if ($Test -eq 'Timer') {
            if (!$output.Contains("PASS: Extended repeated timer delivery.`n") -or
                $output -notmatch 'Extended timer ticks: 0x([0-9a-f]+)' -or
                [Convert]::ToUInt64($Matches[1], 16) -lt 3100) { throw 'Extended timer delivery failed.' }
        }
        foreach ($stage in @('PASS: Cooperative 30000 iterations with private stack integrity.',
            'PASS: Blocking, explicit wake and stale ID rejection.',
            'PASS: 100 return/terminate/reap cycles, exact PMM recovery.',
            'PASS: Live general register sentinels across asynchronous preemption.',
            'PASS: Scheduler idle HLT and timer wake.',
            'PASS: CPU-bound PIT preemption, nested preemption disable, monotonic time.', 'Phase 3 complete.')) {
            if (!$output.Contains($stage + "`n")) { throw "Missing scheduler verification: $stage" }
        }
        foreach ($stat in @(@('Scheduler stress ticks',3200), @('Context switches',30000),
            @('Preemptive switches',700), @('Cooperative yields',30000), @('Idle halts',1))) {
            if ($output -notmatch ($stat[0] + ': 0x([0-9a-f]+)') -or
                [Convert]::ToUInt64($Matches[1],16) -lt $stat[1]) { throw "Scheduler statistic below minimum: $($stat[0])" }
        }
        if ([regex]::Matches($output, 'Thread iterations: 0x[0-9a-f]+').Count -ne 3) { throw 'Missing CPU worker statistics.' }
        foreach ($marker in @('PASS: Phase4 USER CPL3 and independent Ring3-Ring0-Ring3 gateway.',
            'PASS: Phase4 non-yielding user PIT preemption, GPR integrity and mixed kernel progress.',
            'PASS: Phase4 process A cannot write process B private memory.',
            'PASS: Phase4 process B cannot read process A private memory.',
            'PASS: Phase4 kernel read rejected.', 'PASS: Phase4 kernel write rejected.',
            'PASS: Phase4 kernel execute rejected.', 'PASS: Phase4 user data NX.',
            'PASS: Phase4 user stack NX.', 'PASS: Phase4 executable user code write rejected.',
            'PASS: Phase4 user stack lower guard.', 'PASS: Phase4 user stack upper guard.',
            'PASS: Phase4 fault containment and 100 process cycles with exact PMM recovery.', 'Phase 4 complete.')) {
            if (!$output.Contains($marker + "`n")) { throw "Missing Phase4 verification: $marker" }
        }
        foreach ($marker in @('PASS: Phase5A user-copy writable and executable permissions verified.',
            'PASS: Phase5A independently linked ELF reached native syscall dispatch.',
            'PASS: Phase5A SYSCALL observed from CPL3 with trusted TSS kernel stack and active process CR3.',
            'PASS: Phase5A ELF magic, class, endian, machine, truncation, dynamic, filesz, W+X, range, overlap and entry rejection with exact PMM recovery.',
            'USER: Hello from Seyrix userspace', 'PASS: Phase5A SYS_exit deferred reap and exact PMM recovery.')) {
            if (!$output.Contains($marker + "`n")) { throw "Missing Phase5A verification: $marker" }
        }
        foreach ($stat in @(@('Phase5A lifecycle cycles',20), @('Phase5A syscall count',240), @('Phase5A contained user faults',0))) {
            if ($output -notmatch ($stat[0] + ': 0x([0-9a-f]+)') -or
                [Convert]::ToUInt64($Matches[1],16) -lt $stat[1]) { throw "Phase5A statistic below minimum: $($stat[0])" }
        }
        $phase5Counts = @{}
        foreach ($name in @('PMM baseline','PMM final')) {
            if ($output -notmatch ('Phase5A ' + $name + ': 0x([0-9a-f]+)')) { throw "Missing Phase5A count: $name" }
            $phase5Counts[$name] = [Convert]::ToUInt64($Matches[1],16)
        }
        if ($phase5Counts['PMM baseline'] -ne $phase5Counts['PMM final']) { throw 'Phase5A resource mismatch.' }
        foreach ($stat in @(@('Phase4 ticks',1600), @('Phase4 user switches',200),
            @('Phase4 CR3 switches',200), @('Phase4 Ring3 kernel gateway transitions',246),
            @('Phase4 user PIT interrupts',500), @('Phase4 user faults',10),
            @('Phase4 processes created',133))) {
            if ($output -notmatch ($stat[0] + ': 0x([0-9a-f]+)') -or
                [Convert]::ToUInt64($Matches[1],16) -lt $stat[1]) { throw "Phase4 statistic below minimum: $($stat[0])" }
        }
        $counts = @{}
        foreach ($name in @('PMM baseline','PMM final','processes created','processes terminated','processes reaped','invariant failures')) {
            if ($output -notmatch ('Phase4 ' + $name + ': 0x([0-9a-f]+)')) { throw "Missing Phase4 count: $name" }
            $counts[$name] = [Convert]::ToUInt64($Matches[1],16)
        }
        if ($counts['PMM baseline'] -ne $counts['PMM final'] -or $counts['invariant failures'] -ne 0 -or
            $counts['processes created'] -ne $counts['processes terminated'] -or
            $counts['processes created'] -ne $counts['processes reaped']) { throw 'Phase4 resource/lifecycle mismatch.' }
        $pic = Invoke-Qmp @{ execute = 'human-monitor-command'; arguments = @{ 'command-line' = 'info pic' } }
        Set-Content -LiteralPath "$script:Build/smoke-pic.log" -Value $pic -Encoding UTF8
        if ($pic -notmatch 'pic0:.*imr=fe' -or $pic -notmatch 'pic1:.*imr=ff') { throw 'Unexpected PIC masks.' }
    } elseif ($eflags -band 0x200) { throw 'Maskable interrupts remain enabled at fault halt.' }
    if ($state -notmatch 'CPL=0') { throw 'Kernel did not halt in ring 0.' }
    if (!$PanicTest -and $Test -notin @('MissingResponse', 'MalformedResponse')) {
        if ($state -notmatch 'TR =0038' -or $state -notmatch 'IDT=\s+[0-9a-fA-F]+ 00000fff') {
            throw 'Unexpected TSS selector or IDT limit.'
        }
        if ($state -notmatch 'CR0=([0-9a-fA-F]+)' -or !([Convert]::ToUInt64($Matches[1], 16) -band 0x10000)) {
            throw 'CR0.WP disabled.'
        }
        if ($state -notmatch 'EFER=([0-9a-fA-F]+)' -or !([Convert]::ToUInt64($Matches[1], 16) -band 0x800)) {
            throw 'EFER.NXE disabled.'
        }
        if ($output -notmatch 'Seyrix CR3: 0x([0-9a-f]+)') { throw 'Missing owned CR3 diagnostic.' }
        $ownedRoot = [Convert]::ToUInt64($Matches[1], 16)
        if ($state -notmatch 'CR3=([0-9a-fA-F]+)' -or [Convert]::ToUInt64($Matches[1], 16) -ne $ownedRoot) {
            throw 'CPU is not using the Seyrix page-table root.'
        }
    }
    Write-Host "PASS: expected serial output, CPU halted, interrupt state verified (PanicTest=$PanicTest, Test=$Test, RAM=${MemoryMiB}MiB). Log: $serial"
} finally {
    if ($writerQmp) { $writerQmp.Dispose() }
    if ($readerQmp) { $readerQmp.Dispose() }
    if ($client) { $client.Dispose() }
    $process.Refresh()
    if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
    $process.WaitForExit()
    @{ executable=$qemu; arguments=$arguments; pid=$process.Id; exitCode=$process.ExitCode;
       termination='host stops QEMU after guest marker/register verification'; passed=$passed;
       memoryMiB=$MemoryMiB; test=$Test } | ConvertTo-Json -Depth 4 |
        Set-Content -LiteralPath "$script:Build/smoke-result.json"
    $process.Dispose()
}
