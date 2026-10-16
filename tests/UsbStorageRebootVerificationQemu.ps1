param([ValidateSet('512-write10','512-write16','4096-write10','4096-write16','first-valid-boundary','last-valid-boundary','original-snapshot','unknown-mixed','wrong-device-identity','changed-capacity','changed-sector-size','missing-target','duplicate-target-identity','decoy-isolation','invalid-manifest','invalid-manifest-run-id','stale-manifest','missing-backing-image')][string]$Case='')
$ErrorActionPreference='Stop'
if ($PSVersionTable.PSVersion.Major -lt 7) { throw 'USB reboot verification requires PowerShell 7.' }
. "$PSScriptRoot/../scripts/Common.ps1"
$script:Python=Find-Tool 'python3' 'SEYRIX_PYTHON'
$script:Qemu=Get-Qemu
$script:Fixture=Join-Path $PSScriptRoot 'usbwrite/qemu_fixture.py'
$script:RebootFixture=Join-Path $PSScriptRoot 'usbwrite/reboot_fixture.py'
$script:Root=Join-Path $script:Build 'verification/usb-storage-reboot-qemu'
$script:PersistentLedger=Join-Path $script:Build 'verification/usb-storage-write-run-consumption.json'
New-Item -ItemType Directory -Path $script:Root -Force | Out-Null

$matrix=@(
    @{name='512-write10';sector=512;opcode='write10';writerScenario='success';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='512-write16';sector=512;opcode='write16';writerScenario='success';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='4096-write10';sector=4096;opcode='write10';writerScenario='success';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='4096-write16';sector=4096;opcode='write16';writerScenario='success';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='first-valid-boundary';sector=512;opcode='write10';writerScenario='first-valid-lba';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='last-valid-boundary';sector=4096;opcode='write16';writerScenario='last-valid-lba';expected='EXPECTED_PATTERN';state='pattern';bootB='normal'},
    @{name='original-snapshot';sector=512;opcode='write10';writerScenario='readonly';expected='ORIGINAL_SNAPSHOT';state='original';bootB='normal'},
    @{name='unknown-mixed';sector=512;opcode='write10';writerScenario='success';expected='UNKNOWN_CONTENT';state='unknown-mixed';bootB='mixed'},
    @{name='wrong-device-identity';sector=512;opcode='write10';writerScenario='success';expected='TARGET_MISMATCH';state='pattern';bootB='wrong-serial'},
    @{name='changed-capacity';sector=512;opcode='write10';writerScenario='success';expected='TARGET_MISMATCH';state='pattern';bootB='capacity'},
    @{name='changed-sector-size';sector=512;opcode='write10';writerScenario='success';expected='TARGET_MISMATCH';state='pattern';bootB='sector'},
    @{name='missing-target';sector=512;opcode='write10';writerScenario='success';expected='TARGET_MISMATCH';state='pattern';bootB='no-target'},
    @{name='duplicate-target-identity';sector=4096;opcode='write16';writerScenario='success';expected='TARGET_MISMATCH';state='pattern';bootB='duplicate'},
    @{name='decoy-isolation';sector=4096;opcode='write16';writerScenario='success';expected='EXPECTED_PATTERN';state='pattern';bootB='decoy'},
    @{name='invalid-manifest';sector=512;opcode='write10';writerScenario='success';expected='VERIFICATION_ERROR';state='pattern';bootB='invalid-manifest'},
    @{name='invalid-manifest-run-id';sector=512;opcode='write10';writerScenario='success';expected='VERIFICATION_ERROR';state='pattern';bootB='invalid-manifest-run-id'},
    @{name='stale-manifest';sector=512;opcode='write10';writerScenario='success';expected='VERIFICATION_ERROR';state='pattern';bootB='stale-manifest'},
    @{name='missing-backing-image';sector=512;opcode='write10';writerScenario='success';expected='SAFE_BACKING_FAILURE';state='pattern';bootB='missing-backing'}
)
if ($Case) { $matrix=@($matrix | Where-Object { $_.name -eq $Case }) }
if (!$matrix.Count) { throw "Unknown reboot verification case: $Case" }

function Get-SerialText([string]$path) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return '' }
    $text=Get-Content -LiteralPath $path -Raw
    if ($null -eq $text) { return '' }
    return [string]$text
}

function Await-Serial([string]$path,[string]$expected,$process,[int]$seconds=90) {
    $until=[DateTime]::UtcNow.AddSeconds($seconds)
    do {
        $text=Get-SerialText $path
        if ($text -match 'PANIC|Unhandled kernel exception|Page fault') { throw "Kernel failed before marker '$expected': $text" }
        if ($text.Contains($expected)) { return $text }
        $process.Refresh()
        if ($process.HasExited) { throw "QEMU exited before marker '$expected': $text" }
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

function Start-QemuSession([string]$iso,[string]$caseDir,[string]$phase,[string]$targetPath,[string]$targetSerial,[int]$sector,
    [switch]$ReadOnly,[switch]$NoTarget,[string]$SecondPath='', [string]$SecondSerial='', [int]$SecondSector=0,
    [switch]$AllowStartupFailure) {
    $serialLog=Join-Path $caseDir "$phase-serial.log"
    $qemuLog=Join-Path $caseDir "$phase-qemu.log"
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
    $qemuArguments=@('-machine q35,i8042=off','-accel tcg','-m 256M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',
        ('-name seyrix-{0}-{1}' -f $phase,(Split-Path -Leaf $caseDir)),
        ('-serial "file:{0}"' -f $serialLog),"-qmp tcp:127.0.0.1:${port},server=on,wait=off",
        ('-cdrom "{0}"' -f $iso),'-boot d','-device qemu-xhci,id=xhci')
    if (!$NoTarget) {
        $readonlyArg=if ($ReadOnly) { ',readonly=on' } else { '' }
        $qemuArguments+=@(
            ('-drive if=none,id=target,format=raw,file="{0}"{1}' -f $targetPath,$readonlyArg),
            ('-device usb-storage,id=targetdev,drive=target,bus=xhci.0,port=1,serial={0},logical_block_size={1},physical_block_size={1}' -f $targetSerial,$sector))
    }
    if ($SecondPath) {
        $secondSector=if ($SecondSector) { $SecondSector } else { $sector }
        $qemuArguments+=@(
            ('-drive if=none,id=second,format=raw,file="{0}",readonly=on' -f $SecondPath),
            ('-device usb-storage,id=seconddev,drive=second,bus=xhci.0,port=3,serial={0},logical_block_size={1},physical_block_size={1}' -f $SecondSerial,$secondSector))
    }
    if ($phase -eq 'boot-a') { $qemuArguments+='-device usb-kbd,id=keys,bus=xhci.0,port=2' }
    $launch=@{FilePath=$script:Qemu;ArgumentList=$qemuArguments;RedirectStandardError=$qemuLog;PassThru=$true}
    if ($IsWindows) { $launch.WindowStyle='Hidden' }
    $process=Start-Process @launch
    $process.Refresh()
    if ($AllowStartupFailure) {
        if ($process.WaitForExit(5000)) {
            return @{process=$process;client=$null;reader=$null;writer=$null;serialLog=$serialLog;qemuLog=$qemuLog;startupFailure=$true;arguments=$qemuArguments}
        }
    }
    $client=[Net.Sockets.TcpClient]::new()
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        while (!$client.Connected) {
            try { $client.Connect('127.0.0.1',$port) }
            catch {
                $process.Refresh()
                if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) {
                    if ($AllowStartupFailure -and $process.HasExited) {
                        $client.Dispose()
                        return @{process=$process;client=$null;reader=$null;writer=$null;serialLog=$serialLog;qemuLog=$qemuLog;startupFailure=$true;arguments=$qemuArguments}
                    }
                    throw "QMP connection failed: $(if (Test-Path $qemuLog) {Get-Content -LiteralPath $qemuLog -Raw})"
                }
                Start-Sleep -Milliseconds 100
            }
        }
        $stream=$client.GetStream(); $stream.ReadTimeout=10000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
        $greeting=$reader.ReadLine()
        if (!$greeting) { throw 'QMP greeting was empty.' }
        $null=Send-Qmp $writer $reader @{execute='qmp_capabilities'}
        return @{process=$process;client=$client;reader=$reader;writer=$writer;serialLog=$serialLog;qemuLog=$qemuLog;startupFailure=$false;arguments=$qemuArguments;pid=$process.Id;startedUtc=[DateTimeOffset]::UtcNow.ToString('o')}
    } catch {
        $client.Dispose()
        $process.Refresh()
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force; $process.WaitForExit() }
        throw
    }
}

function Get-QemuStats($session,[string]$outputPath) {
    $stats=(Send-Qmp $session.writer $session.reader @{execute='query-blockstats'}).return
    $stats | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath $outputPath -Encoding ascii
    return @($stats | Where-Object { $_.device -in @('target','second') })
}

function Stop-QemuSession($session) {
    if ($session.startupFailure) { return $true }
    try { $null=Send-Qmp $session.writer $session.reader @{execute='quit'} } finally { $session.client.Dispose() }
    if (!$session.process.WaitForExit(30000)) {
        Stop-Process -Id $session.process.Id -Force
        $session.process.WaitForExit()
        throw "QEMU $($session.pid) did not complete a graceful quit."
    }
    $session.process.Refresh()
    if ($session.process.ExitCode -ne 0) { throw "QEMU $($session.pid) exited with $($session.process.ExitCode)." }
    return $true
}

function Parse-WriterResult([string]$text) {
    $matches=[regex]::Matches($text,'USB_WRITE_TRANSACTION_RESULT (\{[^\r\n]+\})')
    if ($matches.Count -ne 1) { throw "Expected one machine-readable writer transaction result; got $($matches.Count)." }
    return $matches[0].Groups[1].Value | ConvertFrom-Json
}

function Parse-VerifierResult([string]$text) {
    $match=[regex]::Match($text,'USB_REBOOT_VERIFY_RESULT (\{[^\r\n]+\})')
    if (!$match.Success) { throw "No machine-readable verifier result was emitted. Serial output: $text" }
    return $match.Groups[1].Value | ConvertFrom-Json
}

function Assert-NoQemuWrites($backends,[string]$role) {
    foreach ($backend in $backends) {
        if ($null -eq $backend.stats.flush_operations) { throw "$role QEMU did not expose per-backend flush counts." }
        if ([long]$backend.stats.wr_operations -ne 0 -or [long]$backend.stats.wr_bytes -ne 0 -or [long]$backend.stats.flush_operations -ne 0) {
            throw "$role observed an unexpected backend write or flush: $($backend.device) $($backend.stats | ConvertTo-Json -Compress)"
        }
    }
}

function New-EmptyTarget([string]$path) {
    if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite test decoy: $path" }
    $stream=[IO.File]::Open($path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try { $stream.SetLength(16MB); $stream.Flush($true) } finally { $stream.Dispose() }
}

function Assert-ZeroImage([string]$path) {
    $stream=[IO.File]::OpenRead($path)
    try {
        if ($stream.Length -ne 16MB) { throw "Decoy image length changed unexpectedly: $($stream.Length)" }
        $buffer=New-Object byte[] 65536
        while (($read=$stream.Read($buffer,0,$buffer.Length)) -gt 0) {
            for ($i=0;$i -lt $read;++$i) { if ($buffer[$i] -ne 0) { throw "Read-only verifier changed a byte in decoy image $path." } }
        }
    } finally { $stream.Dispose() }
}

function Invoke-LedgerRegression([string]$directory) {
    $testRoot=Join-Path $directory ('ledger-regression-'+[guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $testRoot -Force | Out-Null
    $ledger=Join-Path $testRoot 'consumed.json'
    $run1=[guid]::NewGuid().ToString('N'); $run2=[guid]::NewGuid().ToString('N')
    & $script:Python $script:RebootFixture consume-run --ledger $ledger --run-id $run1 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Run ledger initial consume failed.' }
    & $script:Python $script:RebootFixture consume-run --ledger $ledger --run-id $run1 2>&1 | Out-Null
    $duplicateRejected=$LASTEXITCODE -ne 0
    if (!$duplicateRejected) { throw 'Run ledger accepted a duplicate consumed ID.' }
    $saved=Join-Path $testRoot 'consumed.saved.json'
    Move-Item -LiteralPath $ledger -Destination $saved
    & $script:Python $script:RebootFixture consume-run --ledger $ledger --run-id $run2 2>&1 | Out-Null
    $missingRejected=$LASTEXITCODE -ne 0
    Move-Item -LiteralPath $saved -Destination $ledger
    if (!$missingRejected) { throw 'Run ledger reinitialized a missing ledger despite its initialization sentinel.' }
    Set-Content -LiteralPath $ledger -Value '{corrupt' -Encoding ascii
    & $script:Python $script:RebootFixture consume-run --ledger $ledger --run-id $run2 2>&1 | Out-Null
    $corruptRejected=$LASTEXITCODE -ne 0
    if (!$corruptRejected) { throw 'Run ledger accepted a corrupted record.' }
    return [ordered]@{duplicate_id_rejected=$duplicateRejected;missing_ledger_rejected=$missingRejected;corrupt_ledger_rejected=$corruptRejected;status='PASS'}
}

$ledgerRegression=Invoke-LedgerRegression $script:Root
$summaries=@()
foreach ($test in $matrix) {
    $caseDir=Join-Path $script:Root ($test.name+'-'+[guid]::NewGuid().ToString('N'))
    $verifierManifest=''
    $verifyResult=$null
    $bootBOutcomeSource='VERIFIER_RESULT'
    $hostPreflightObserved=$false
    $created=& $script:Python $script:Fixture create --directory $caseDir --sector $test.sector --opcode $test.opcode --scenario $test.writerScenario | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw "Fixture creation failed for $($test.name)." }
    $manifestPath=[IO.Path]::GetFullPath($created.manifest)
    $configPath=[IO.Path]::GetFullPath($created.config)
    $config=Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
    $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $targetPath=[IO.Path]::GetFullPath($manifest.target_path)
    $null=& $script:Python $script:Fixture preflight --manifest $manifestPath | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw "Disposable regular-file fixture preflight failed for $($test.name)." }
    & $script:Python $script:RebootFixture pack-manifest --manifest $manifestPath --output (Join-Path $caseDir 'verifier.bin') | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Verifier manifest generation failed for $($test.name)." }
    & $script:Python $script:RebootFixture validate-manifest --binary (Join-Path $caseDir 'verifier.bin') | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Verifier manifest freshness check failed for $($test.name)." }

    & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageWriteExperimental -UsbWriteRunConfig $configPath -BootCheckpoint 0
    if (!$?) { throw "Experimental writer build failed for $($test.name)." }
    $writerIso=Join-Path $script:Build 'usb-write-experimental/seyrix-usb-write-experimental.iso'
    $readonlyA=$test.writerScenario -eq 'readonly'
    $bootA=Start-QemuSession $writerIso $caseDir 'boot-a' $targetPath $manifest.usb_serial_attached $test.sector -ReadOnly:$readonlyA
    try {
        $null=Await-Serial $bootA.serialLog 'USB WRITE EXPERIMENTAL build: no initramfs mount, shell, or syscall initialization.' $bootA.process
        $null=Await-Serial $bootA.serialLog $manifest.confirmation $bootA.process
        Send-Confirmation $bootA.writer $bootA.reader $manifest.confirmation
        $transactionText=if ($readonlyA) { 'WRITE_OUTCOME_UNKNOWN:' } else { 'USB_WRITE_PASS: exact pattern readback verified' }
        $null=Await-Serial $bootA.serialLog $transactionText $bootA.process
        $writerLog=Await-Serial $bootA.serialLog 'USB_WRITE_TRANSACTION_RESULT {' $bootA.process
        $writerResult=Parse-WriterResult $writerLog
        if ($writerResult.run_id -cne $manifest.run_id) { throw 'Writer transaction result run ID does not match the fixture.' }
        if ($readonlyA) {
            if ($writerResult.result -cne 'WRITE_OUTCOME_UNKNOWN' -or $writerResult.failure_reason -cne 'write_transport_or_csw_uncertain' -or !$writerResult.lease_frozen -or $writerResult.lease_released) { throw "Read-only target did not conservatively freeze the uncertain transaction lease: $($writerResult | ConvertTo-Json -Compress)" }
        } elseif ($writerResult.result -cne 'PATTERN_VERIFIED' -or $writerResult.failure_reason -cne 'none' -or !$writerResult.lease_released -or $writerResult.lease_frozen) {
            throw "Writer did not record an exact completed transaction: $($writerResult | ConvertTo-Json -Compress)"
        }
        $bootAStats=Get-QemuStats $bootA (Join-Path $caseDir 'boot-a-blockstats.json')
        if ($bootAStats.Count -ne 1) { throw "Boot A expected one USB storage backend; got $($bootAStats.Count)." }
        $targetStats=$bootAStats[0].stats
        if ($readonlyA) {
            if ([long]$targetStats.wr_operations -ne 0 -or [long]$targetStats.wr_bytes -ne 0 -or [long]$targetStats.flush_operations -ne 0) { throw 'Read-only Boot A backend unexpectedly observed a successful write or flush.' }
        } elseif ([long]$targetStats.wr_operations -ne 1 -or [long]$targetStats.wr_bytes -ne 4096 -or [long]$targetStats.flush_operations -ne 1) {
            throw "Boot A did not observe exactly one 4096-byte WRITE and one flush: $($targetStats | ConvertTo-Json -Compress)"
        }
        $bootAPid=$bootA.pid
        Stop-QemuSession $bootA | Out-Null
    } catch {
        if (!$bootA.process.HasExited) { $bootA.client.Dispose(); Stop-Process -Id $bootA.process.Id -Force; $bootA.process.WaitForExit() }
        throw
    }
    if (!$bootA.process.HasExited) { throw 'Boot A process was not fully shut down before Boot B.' }

    $writeState=if ($readonlyA) { 'original' } else { 'pattern' }
    $null=& $script:Python $script:RebootFixture verify-whole-image --manifest $manifestPath --phase after-boot-a --state $writeState | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw "Whole-image byte model failed after Boot A for $($test.name)." }
    $hostWriterResult=Get-Content -LiteralPath (Join-Path $caseDir 'whole-image-result-after-boot-a.json') -Raw | ConvertFrom-Json
    if (!$hostWriterResult.whole_image_byte_for_byte_match) { throw 'Boot A whole-image check did not establish an exact byte-level result.' }
    if ($test.name -eq '512-write10') {
        $replay=& $script:Python $script:RebootFixture consume-run --ledger $script:PersistentLedger --run-id $manifest.run_id 2>&1 | Out-String
        $replayRejected=$LASTEXITCODE -ne 0
        if (!$replayRejected) { throw 'Persistent QEMU harness ledger accepted a previously consumed Boot A run ID.' }
    } else { $replayRejected=$false }

    $mutationOffset=$null; $mutationByte=$null; $truncateTo=$null; $secondPath=''; $secondSerial=''; $targetSerial=$manifest.usb_serial_expected
    $targetSector=$test.sector; $noTarget=$false; $missingBacking=$false
    switch ($test.bootB) {
        'mixed' {
            $snapshot=[Convert]::FromHexString($config.snapshot_hex); $pattern=[Convert]::FromHexString($config.pattern_hex)
            $mutationByte=0
            while ($mutationByte -eq $snapshot[0] -or $mutationByte -eq $pattern[0]) { ++$mutationByte }
            $mutationOffset=[long]$config.physical_scratch_lba*[long]$config.sector_size
            $hostStream=[IO.File]::Open($targetPath,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
            try { $null=$hostStream.Seek($mutationOffset,[IO.SeekOrigin]::Begin); $hostStream.WriteByte([byte]$mutationByte); $hostStream.Flush($true) } finally { $hostStream.Dispose() }
        }
        'wrong-serial' { $targetSerial='BAD-'+$manifest.run_id.Substring(0,16) }
        'capacity' {
            $truncateTo=[long]$config.target_bytes-[long]$test.sector
            $hostStream=[IO.File]::Open($targetPath,[IO.FileMode]::Open,[IO.FileAccess]::Write,[IO.FileShare]::None)
            try { $hostStream.SetLength($truncateTo); $hostStream.Flush($true) } finally { $hostStream.Dispose() }
        }
        'sector' { $targetSector=if ($test.sector -eq 512) {4096} else {512} }
        'no-target' { $noTarget=$true }
        'duplicate' {
            $secondPath=Join-Path $caseDir 'duplicate-target.img'; New-EmptyTarget $secondPath; $secondSerial=$targetSerial
        }
        'decoy' {
            $secondPath=Join-Path $caseDir 'decoy-target.img'; New-EmptyTarget $secondPath; $secondSerial='DEC-'+$manifest.run_id.Substring(0,16)
        }
        'invalid-manifest' {
            & $script:Python $script:RebootFixture mutate-manifest --binary (Join-Path $caseDir 'verifier.bin') --output (Join-Path $caseDir 'verifier-invalid.bin') --kind invalid-crc | Out-Null
            if ($LASTEXITCODE -ne 0) { throw 'Failed to create invalid-CRC verifier manifest.' }
            $verifierManifest=Join-Path $caseDir 'verifier-invalid.bin'
            $invalidOutput=& $script:Python $script:RebootFixture validate-manifest --binary $verifierManifest 2>&1 | Out-String
            $invalidRejected=$LASTEXITCODE -ne 0 -and $invalidOutput.Contains('manifest CRC32 is invalid')
            $invalidBuildRejected=$false
            try {
                & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageRebootVerifier -UsbVerifierManifest $verifierManifest -BootCheckpoint 0
                $invalidBuildRejected=!$?
            } catch { $invalidBuildRejected=$true }
            if (!$invalidRejected -or !$invalidBuildRejected) { throw "Invalid-CRC verifier manifest was not rejected by both host validation and the verifier build entry: $invalidOutput" }
            $hostPreflightObserved=$true
            $verifyResult=[ordered]@{classification='VERIFICATION_ERROR';reason='mandatory_host_preflight_invalid_manifest_crc';verifier_emitted=$false;boot='NOT_STARTED'}
            $bootBOutcomeSource='HOST_PREFLIGHT'
        }
        'invalid-manifest-run-id' {
            & $script:Python $script:RebootFixture mutate-manifest --binary (Join-Path $caseDir 'verifier.bin') --output (Join-Path $caseDir 'verifier-malformed-run-id.bin') --kind malformed-run-id | Out-Null
            if ($LASTEXITCODE -ne 0) { throw 'Failed to create malformed-run-ID verifier manifest.' }
            $verifierManifest=Join-Path $caseDir 'verifier-malformed-run-id.bin'
        }
        'stale-manifest' {
            & $script:Python $script:RebootFixture mutate-manifest --binary (Join-Path $caseDir 'verifier.bin') --output (Join-Path $caseDir 'verifier-stale.bin') --kind stale | Out-Null
            if ($LASTEXITCODE -ne 0) { throw 'Failed to create stale verifier manifest.' }
            $staleOutput=& $script:Python $script:RebootFixture validate-manifest --binary (Join-Path $caseDir 'verifier-stale.bin') 2>&1 | Out-String
            $staleRejected=$LASTEXITCODE -ne 0 -and $staleOutput.Contains('stale or future dated')
            $staleBuildRejected=$false
            try {
                & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageRebootVerifier -UsbVerifierManifest (Join-Path $caseDir 'verifier-stale.bin') -BootCheckpoint 0
                $staleBuildRejected=!$?
            } catch { $staleBuildRejected=$true }
            if (!$staleRejected -or !$staleBuildRejected) { throw "Stale verifier manifest was not rejected by both host freshness and the verifier build entry: $staleOutput" }
            $hostPreflightObserved=$true
            $verifyResult=[ordered]@{classification='VERIFICATION_ERROR';reason='mandatory_host_preflight_stale_manifest';verifier_emitted=$false;boot='NOT_STARTED'}
            $bootBOutcomeSource='HOST_PREFLIGHT'
        }
        'missing-backing' { $missingBacking=$true }
    }
    if ($test.bootB -notin @('invalid-manifest','invalid-manifest-run-id','stale-manifest')) { $verifierManifest=Join-Path $caseDir 'verifier.bin' }
    if ($test.bootB -in @('invalid-manifest','stale-manifest')) {
        $verifyResult | Add-Member -NotePropertyName expected -NotePropertyValue $test.expected -Force
        $verifyResult | Add-Member -NotePropertyName host_preflight_observed -NotePropertyValue $hostPreflightObserved -Force
        $verifierBuild='NOT RUN (mandatory host preflight rejected the manifest before packaging)'
        $actualClass='VERIFICATION_ERROR'; $observed=$hostPreflightObserved; $bootBPid=$null; $bootBStats=@(); $bootBSerial=''; $freshProcess=$false
    } else {
        & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageRebootVerifier -UsbVerifierManifest $verifierManifest -BootCheckpoint 0
        if (!$?) { throw "Independent verifier build failed for $($test.name)." }
        $verifierBuild=Join-Path $script:Build 'usb-storage-reboot-verifier/seyrix-usb-storage-reboot-verifier.iso'
        $movedPath=''
        if ($missingBacking) {
            $movedPath=$targetPath+'.temporarily-missing'
            Move-Item -LiteralPath $targetPath -Destination $movedPath
        }
        $bootB=$null
        try {
            $bootB=Start-QemuSession $verifierBuild $caseDir 'boot-b' $targetPath $targetSerial $targetSector -ReadOnly:$true -NoTarget:$noTarget -SecondPath $secondPath -SecondSerial $secondSerial -SecondSector $targetSector -AllowStartupFailure:$missingBacking
            if ($bootB.startupFailure) {
                $actualClass='SAFE_BACKING_FAILURE'; $observed=$missingBacking; $bootBPid=$bootB.process.Id; $bootBStats=@(); $bootBSerial=Get-Content -LiteralPath $bootB.qemuLog -Raw -ErrorAction SilentlyContinue; $freshProcess=$false
                $verifyResult=[ordered]@{classification='NOT_EMITTED';reason='qemu_rejected_missing_readonly_backing';verifier_emitted=$false;boot='QEMU_STARTUP_FAILURE'}
                $bootBOutcomeSource='HOST_QEMU_STARTUP'
            } else {
                if ($bootB.pid -eq $bootAPid) { throw 'Boot B reused Boot A process identity; fresh-process requirement not established.' }
                if ($bootA.process.HasExited -ne $true) { throw 'Boot B started before Boot A exited.' }
                $bootBSerial=Await-Serial $bootB.serialLog 'USB_REBOOT_VERIFY_RESULT {' $bootB.process
                $verifyResult=Parse-VerifierResult $bootBSerial
                $actualClass=[string]$verifyResult.classification
                $bootBPid=$bootB.pid; $freshProcess=$true
                if ($missingBacking) {
                    $observed=$actualClass -in @('VERIFICATION_ERROR','TARGET_MISMATCH')
                    if ($observed) { $actualClass='SAFE_BACKING_FAILURE'; $bootBOutcomeSource='VERIFIER_SAFE_REJECTION' }
                } else { $observed=$actualClass -ceq $test.expected }
                if (!$observed) { throw "Verifier classification mismatch: expected $($test.expected), observed $actualClass ($($verifyResult.reason))." }
                $bootBStats=Get-QemuStats $bootB (Join-Path $caseDir 'boot-b-blockstats.json')
                Assert-NoQemuWrites $bootBStats 'Boot B'
                $expectedBackends=if ($secondPath) {2} else {1}
                if (!$noTarget -and !$missingBacking -and $bootBStats.Count -ne $expectedBackends) { throw "Boot B enumerated an unexpected number of USB backends: $($bootBStats.Count)." }
                $bootBTargetStats=@($bootBStats | Where-Object device -eq 'target')
                $scratchReadExpected=$test.expected -in @('EXPECTED_PATTERN','ORIGINAL_SNAPSHOT','UNKNOWN_CONTENT')
                if ($scratchReadExpected -and (!$bootBTargetStats.Count -or $bootBTargetStats[0].stats.rd_bytes -le 0)) { throw 'Boot B verifier did not issue observed read traffic to the target backend for a content classification.' }
                Stop-QemuSession $bootB | Out-Null
            }
        } finally {
            if ($bootB -and !$bootB.startupFailure) {
                $bootB.process.Refresh()
                if (!$bootB.process.HasExited) {
                    try { Stop-QemuSession $bootB | Out-Null }
                    catch {
                        if ($bootB.client) { $bootB.client.Dispose() }
                        $bootB.process.Refresh()
                        if (!$bootB.process.HasExited) { Stop-Process -Id $bootB.process.Id -Force; $bootB.process.WaitForExit() }
                    }
                }
            }
            if ($missingBacking -and (Test-Path -LiteralPath $movedPath -PathType Leaf)) {
                $unexpectedPath=''
                if (Test-Path -LiteralPath $targetPath) {
                    $unexpectedPath=$targetPath+'.created-by-qemu'
                    Move-Item -LiteralPath $targetPath -Destination $unexpectedPath
                }
                Move-Item -LiteralPath $movedPath -Destination $targetPath
                if ($unexpectedPath) { throw "QEMU created an unexpected file at the missing backing path: $unexpectedPath" }
            }
        }
        if ($missingBacking -and !$observed) { throw "Missing backing image was not safely rejected: $actualClass" }
    }

    $expectedState=$test.state
    $wholeArgs=@($script:RebootFixture,'verify-whole-image','--manifest',$manifestPath,'--phase','after-boot-b','--state',$expectedState)
    if ($null -ne $mutationOffset) { $wholeArgs+=@('--mutation-offset',[string]$mutationOffset,'--mutation-byte',[string]$mutationByte) }
    if ($null -ne $truncateTo) { $wholeArgs+=@('--truncate-to',[string]$truncateTo) }
    & $script:Python @wholeArgs | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Boot B whole-image verification failed for $($test.name)." }
    $wholeResult=Get-Content -LiteralPath (Join-Path $caseDir 'whole-image-result-after-boot-b.json') -Raw | ConvertFrom-Json
    if (!$wholeResult.whole_image_byte_for_byte_match) { throw 'Boot B changed bytes beyond the expected host mutation model.' }
    $expectScratchOnly=$test.bootB -ne 'capacity'
    if ($expectScratchOnly -and !$wholeResult.only_declared_scratch_interval_changed) { throw 'Whole-image verification found an unexpected out-of-scratch change.' }
    if ($test.bootB -in @('duplicate','decoy')) {
        Assert-ZeroImage $secondPath
    }
    $summary=[ordered]@{
        name=$test.name;run_id=$manifest.run_id;expected_classification=$test.expected;actual_classification=$actualClass;classification_source=$bootBOutcomeSource;expected_classification_observed=$observed
        writer_transaction=$writerResult;host_whole_image_after_a=$hostWriterResult;host_whole_image_after_b=$wholeResult
        boot_a_pid=$bootAPid;boot_a_exit_code=$bootA.process.ExitCode;boot_a_shutdown='QMP quit; process exited before Boot B'
        boot_b_pid=$bootBPid;boot_b_fresh_process=$freshProcess;boot_b_result=if ($test.bootB -in @('invalid-manifest','stale-manifest')) {$verifyResult} else {$verifyResult}
        boot_a_stats=$targetStats;boot_b_backends=$bootBStats;host_test_mutation=@{offset=$mutationOffset;byte=$mutationByte;truncate_to=$truncateTo;temporarily_missing=$missingBacking}
        persistent_run_replay_rejected=$replayRejected;verifier_build=$verifierBuild;serial_a=$bootA.serialLog;serial_b=if ($test.bootB -in @('invalid-manifest','stale-manifest')) {''} else {Join-Path $caseDir 'boot-b-serial.log'}
    }
    $summary | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $caseDir 'qemu-result.json') -Encoding ascii
    $summaries+=,$summary
    Write-Host "PASS: $($test.name) expected=$($test.expected) actual=$actualClass freshBoot=$freshProcess"
}
$summaries | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $script:Root 'results.json') -Encoding ascii
$ledgerRegression | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $script:Root 'run-ledger-regression.json') -Encoding ascii
Write-Host "PASS: Phase 8B.3 fresh-process QEMU reboot matrix completed $($summaries.Count) cases; full-image comparisons and Boot B zero-write/zero-flush checks passed."
