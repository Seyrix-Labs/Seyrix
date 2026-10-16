param([ValidateSet('512-write10','512-write16','4096-write10','4096-write16','readonly-rejection','missing-target','duplicate-target','unique-target-with-decoy','out-of-bounds','first-valid-lba','last-valid-lba')][string]$Case='')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=Find-Tool 'python3' 'SEYRIX_PYTHON'
$root=Join-Path $script:Build 'verification/usb-storage-write-qemu'
New-Item -ItemType Directory -Path $root -Force | Out-Null
$matrix=@(
    @{name='512-write10';sector=512;opcode='write10';scenario='success';build=$true},
    @{name='512-write16';sector=512;opcode='write16';scenario='success';build=$true},
    @{name='4096-write10';sector=4096;opcode='write10';scenario='success';build=$true},
    @{name='4096-write16';sector=4096;opcode='write16';scenario='success';build=$true},
    @{name='readonly-rejection';sector=512;opcode='write10';scenario='readonly';build=$true},
    @{name='missing-target';sector=512;opcode='write10';scenario='missing-target';build=$true},
    @{name='duplicate-target';sector=512;opcode='write10';scenario='duplicate-target';build=$true},
    @{name='unique-target-with-decoy';sector=4096;opcode='write16';scenario='decoy-target';build=$true},
    @{name='out-of-bounds';sector=512;opcode='write10';scenario='out-of-bounds';build=$true},
    @{name='first-valid-lba';sector=512;opcode='write10';scenario='first-valid-lba';build=$true},
    @{name='last-valid-lba';sector=4096;opcode='write16';scenario='last-valid-lba';build=$true}
)
if ($Case) { $matrix=@($matrix | Where-Object { $_.name -eq $Case }) }

function Get-SerialText([string]$path) {
    if (!(Test-Path -LiteralPath $path)) { return '' }
    $value=Get-Content -LiteralPath $path -Raw
    if ($null -eq $value) { return '' }
    return [string]$value
}
function Await-Serial([string]$path,[string]$expected,$qemu,[int]$seconds=60) {
    $until=[DateTime]::UtcNow.AddSeconds($seconds)
    do {
        $text=Get-SerialText $path
        if ($text -match 'PANIC|Unhandled kernel exception|Page fault') { throw "Kernel failed before marker '$expected': $text" }
        if ($expected -like 'write-*' -and $text -match 'USB experimental target selection rejected|USB experimental ownership lease rejected') { throw "Experimental target failed before run-bound authorization: $text" }
        if ($expected -eq 'USB_WRITE_PASS: exact pattern readback verified' -and $text -match 'USB experimental target selection rejected|USB experimental ownership lease rejected') { throw "Experimental target was rejected before the bounded write: $text" }
        if ($text.Contains($expected)) { return $text }
        if ($qemu.HasExited) { throw "QEMU exited before marker '$expected': $text" }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $until)
    throw "Timed out waiting for '$expected'. Serial log: $path"
}
function Send-Qmp($writer,$reader,$message) {
    $writer.WriteLine(($message | ConvertTo-Json -Depth 12 -Compress))
    do {
        $line=$reader.ReadLine()
        if ($null -eq $line) { throw 'QMP closed the connection.' }
        $reply=$line | ConvertFrom-Json
    } while ($reply.PSObject.Properties.Name -contains 'event')
    if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 12) }
    return $reply
}
function Send-Confirmation($writer,$reader,[string]$phrase) {
    $keys=@{' '='spc';'-'='minus';'_'='shift-minus';"`n"='ret'}
    foreach ($character in ($phrase+"`n").ToCharArray()) {
        $key=[string]$character
        if ($keys.ContainsKey($key)) { $key=$keys[$key] }
        $null=Send-Qmp $writer $reader @{execute='human-monitor-command';arguments=@{'command-line'="sendkey $key 35"}}
        Start-Sleep -Milliseconds 45
    }
}
function Start-ExperimentQemu([string]$iso,[string]$manifestPath,[string]$caseName) {
    $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $caseDir=Split-Path -Parent $manifestPath
    $target=$manifest.target_path
    $serial="SYR-$($manifest.run_id.Substring(0,16))"
    if ($manifest.scenario -eq 'missing-target') { $serial=$manifest.usb_serial_attached }
    $readOnly=if ($manifest.scenario -eq 'readonly') { ',readonly=on' } else { '' }
    $qemuPath=Get-Qemu
    $serialLog=Join-Path $caseDir 'serial.log'; $qemuLog=Join-Path $caseDir 'qemu.log'
    if (Test-Path $serialLog) { Remove-Item -LiteralPath $serialLog -Force }
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
    $arguments=@('-machine q35,i8042=off','-accel tcg','-m 256M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',
        ('-serial "file:{0}"' -f $serialLog),"-qmp tcp:127.0.0.1:${port},server=on,wait=off",('-cdrom "{0}"' -f $iso),'-boot d','-device qemu-xhci,id=xhci',
        ('-drive if=none,id=target,format=raw,file="{0}"{1}' -f $target,$readOnly),
        ('-device usb-storage,id=targetdev,drive=target,bus=xhci.0,port=1,serial={0},logical_block_size={1},physical_block_size={1}' -f $serial,$manifest.sector_size),
        '-device usb-kbd,id=keys,bus=xhci.0,port=2')
    if ($manifest.extra_target) {
        $second=$manifest.extra_target
        $arguments+=@(
            ('-drive if=none,id=second,format=raw,file="{0}"' -f $second.path),
            ('-device usb-storage,id=seconddev,drive=second,bus=xhci.0,port=3,serial={0},logical_block_size={1},physical_block_size={1}' -f $second.serial,$manifest.sector_size))
    }
    $launch=@{FilePath=$qemuPath;ArgumentList=$arguments;RedirectStandardError=$qemuLog;PassThru=$true}
    if ($IsWindows) { $launch.WindowStyle='Hidden' }
    $process=Start-Process @launch
    $client=[Net.Sockets.TcpClient]::new()
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        while (!$client.Connected) {
            try { $client.Connect('127.0.0.1',$port) }
            catch { if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) { throw "QMP connection failed: $(Get-Content -LiteralPath $qemuLog -Raw)" }; Start-Sleep -Milliseconds 100 }
        }
        $stream=$client.GetStream(); $stream.ReadTimeout=10000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
        $null=$reader.ReadLine()
        $null=Send-Qmp $writer $reader @{execute='qmp_capabilities'}
        $null=Await-Serial $serialLog 'USB WRITE EXPERIMENTAL build: no initramfs mount, shell, or syscall initialization.' $process 60
        $caseResult=$null
        if ($manifest.scenario -in @('success','readonly','decoy-target','first-valid-lba','last-valid-lba')) {
            $null=Await-Serial $serialLog $manifest.confirmation $process 60
            Send-Confirmation $writer $reader $manifest.confirmation
            if ($manifest.scenario -eq 'readonly') { $caseResult='WRITE_OUTCOME_UNKNOWN: WRITE transport/CSW ambiguous' }
            else { $caseResult='USB_WRITE_PASS: exact pattern readback verified' }
        } elseif ($manifest.scenario -eq 'missing-target' -or $manifest.scenario -eq 'duplicate-target') {
            $caseResult='USB experimental target selection rejected'
        } else { $caseResult='USB experimental ownership lease rejected' }
        $null=Await-Serial $serialLog $caseResult $process 60
        if ($manifest.scenario -in @('success','decoy-target','first-valid-lba','last-valid-lba') -and !(Get-SerialText $serialLog).Contains('USB PHASE: key delivered to TTY.')) { throw 'The USB keyboard did not deliver the one-time confirmation to the TTY.' }
        $stats=(Send-Qmp $writer $reader @{execute='query-blockstats'}).return
        $stats | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $caseDir 'blockstats.json') -Encoding ascii
        $usbStats=@($stats | Where-Object { $_.device -in @('target','second') })
        $expectedBackends=if ($manifest.extra_target) { 2 } else { 1 }
        if ($usbStats.Count -ne $expectedBackends) { throw "QEMU did not report all $expectedBackends USB backends: $($stats | ConvertTo-Json -Depth 20 -Compress)" }
        foreach ($backend in $usbStats) {
            if ($null -eq $backend.stats.flush_operations) { throw 'QEMU did not expose per-backend flush operation counts.' }
            if ($backend.device -eq 'target' -and $manifest.scenario -in @('success','decoy-target','first-valid-lba','last-valid-lba')) {
                if ($backend.stats.wr_bytes -ne 4096 -or $backend.stats.wr_operations -ne 1 -or $backend.stats.flush_operations -ne 1) { throw "Target backend write/flush counts differ from one 4096-byte transaction: $($backend.stats | ConvertTo-Json -Compress)" }
            } elseif ($backend.stats.wr_bytes -ne 0 -or $backend.stats.wr_operations -ne 0 -or $backend.stats.flush_operations -ne 0) {
                throw "A protected or rejected USB backend observed a write/flush: $($backend.device) $($backend.stats | ConvertTo-Json -Compress)"
            }
        }
        return @{process=$process;client=$client;serialLog=$serialLog;qemuLog=$qemuLog;stats=$usbStats;caseDir=$caseDir}
    } catch {
        $client.Dispose()
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.WaitForExit()
        throw
    }
}

$caseSummaries=@()
foreach ($scenarioCase in $matrix) {
    $caseDir=Join-Path $root ($scenarioCase.name+'-'+[guid]::NewGuid().ToString('N'))
    $created=& $python "$PSScriptRoot/usbwrite/qemu_fixture.py" create --directory $caseDir --sector $scenarioCase.sector --opcode $scenarioCase.opcode --scenario $scenarioCase.scenario | ConvertFrom-Json
    $manifestPath=[IO.Path]::GetFullPath($created.manifest)
    $configPath=[IO.Path]::GetFullPath($created.config)
    $null=& $python "$PSScriptRoot/usbwrite/qemu_fixture.py" preflight --manifest $manifestPath | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw "Disposable QEMU target preflight failed for $($scenarioCase.name)." }
    & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageWriteExperimental -UsbWriteRunConfig $configPath -BootCheckpoint 0
    if (!$?) { throw "Experimental ISO build failed for $($scenarioCase.name)." }
    $run=Start-ExperimentQemu (Join-Path $script:Build 'usb-write-experimental/seyrix-usb-write-experimental.iso') $manifestPath $scenarioCase.name
    try {
        $caseStats=$run.stats
        $serialPath=$run.serialLog
    } finally {
        $run.client.Dispose()
        if (!$run.process.HasExited) { Stop-Process -Id $run.process.Id -Force }
        $run.process.WaitForExit()
    }
    $null=& $python "$PSScriptRoot/usbwrite/qemu_fixture.py" verify --manifest $manifestPath | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw "Host image verification failed for $($scenarioCase.name)." }
    $result=Get-Content -LiteralPath (Join-Path $caseDir 'result.json') -Raw | ConvertFrom-Json
    $summary=[ordered]@{
        name=$scenarioCase.name;scenario=$scenarioCase.scenario;runId=(Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json).run_id
        result=$result.status;targetChanged=$result.target_changed;targetSha256=$result.target_final_sha256
        writeOperations=@($caseStats | Where-Object device -eq 'target' | ForEach-Object { $_.stats.wr_operations })[0]
        writeBytes=@($caseStats | Where-Object device -eq 'target' | ForEach-Object { $_.stats.wr_bytes })[0]
        flushOperations=@($caseStats | Where-Object device -eq 'target' | ForEach-Object { $_.stats.flush_operations })[0]
        scratchLba=$result.scratch_lba;scratchBytes=$result.scratch_bytes;onlyScratchChanged=$result.only_declared_scratch_interval_changed
        serialLog=$serialPath
    }
    $summary | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $caseDir 'qemu-result.json') -Encoding ascii
    $caseSummaries+=,$summary
    Write-Host "PASS: $($scenarioCase.name) ($($scenarioCase.scenario))"
}
$caseSummaries | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $root 'results.json') -Encoding ascii
Write-Host 'PASS: disposable-file QEMU matrix covered 512/4096 blocks, WRITE(10/16), valid interval edges, one flush/readback, readonly rejection, missing/duplicate target, decoy selection, capacity bounds, host bytes and USB keyboard confirmation.'
