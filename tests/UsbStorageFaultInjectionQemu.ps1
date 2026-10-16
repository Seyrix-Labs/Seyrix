param([ValidateSet('disconnect-after-write-data','disconnect-before-readback','lose-xhci-write-data-completion','delay-xhci-write-data-completion','lose-xhci-flush-csw-completion','backend-write-error','backend-flush-error','backend-readback-error')][string]$Case='')
$ErrorActionPreference='Stop'
if ($PSVersionTable.PSVersion.Major -lt 7) { throw 'USB fault injection requires PowerShell 7.' }
. "$PSScriptRoot/../scripts/Common.ps1"
$script:Python=Find-Tool 'python3' 'SEYRIX_PYTHON'
$script:Qemu=Get-Qemu
$script:Fixture=Join-Path $PSScriptRoot 'usbwrite/fault_fixture.py'
$script:QemuFixture=Join-Path $PSScriptRoot 'usbwrite/qemu_fixture.py'
$script:RebootFixture=Join-Path $PSScriptRoot 'usbwrite/reboot_fixture.py'
$script:Root=Join-Path $script:Build 'verification/usb-storage-fault-qemu'
New-Item -ItemType Directory -Path $script:Root -Force | Out-Null

$matrix=@(
    @{name='disconnect-after-write-data';sector=512;opcode='write10';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='device_disconnect';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=0},
    @{name='disconnect-before-readback';sector=4096;opcode='write16';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='device_disconnect';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=1},
    @{name='backend-write-error';sector=512;opcode='write10';expectedMedia='original';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='block_io_error';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=0},
    @{name='backend-flush-error';sector=4096;opcode='write16';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='block_io_error';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=1},
    @{name='backend-readback-error';sector=512;opcode='write16';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='block_io_error';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=1},
    @{name='lose-xhci-write-data-completion';sector=4096;opcode='write10';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='xhci_completion_suppressed';expectedQuarantine=$true;expectedWrites=1;expectedFlushes=0},
    @{name='delay-xhci-write-data-completion';sector=512;opcode='write10';expectedMedia='pattern';expectedWriter='PATTERN_VERIFIED';expectedFault='xhci_completion_delayed';expectedQuarantine=$false;expectedWrites=1;expectedFlushes=1},
    @{name='lose-xhci-flush-csw-completion';sector=4096;opcode='write16';expectedMedia='pattern';expectedWriter='WRITE_OUTCOME_UNKNOWN';expectedFault='xhci_completion_suppressed';expectedQuarantine=$true;expectedWrites=1;expectedFlushes=1}
)
if ($Case) { $matrix=@($matrix | Where-Object { $_.name -ceq $Case }) }
if (!$matrix.Count) { throw "Unknown USB fault injection case: $Case" }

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
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $until)
    throw "Timed out waiting for '$expected'. Serial log: $path"
}

function Send-Qmp($session,$message) {
    $session.writer.WriteLine(($message | ConvertTo-Json -Depth 20 -Compress))
    do {
        $line=$session.reader.ReadLine()
        if ($null -eq $line) { throw 'QMP closed the connection.' }
        $reply=$line | ConvertFrom-Json
        if ($reply.PSObject.Properties.Name -contains 'event') { $session.events+=,$reply; continue }
    } while (!($reply.PSObject.Properties.Name -contains 'return') -and !($reply.PSObject.Properties.Name -contains 'error'))
    if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 12) }
    return $reply
}

function Wait-QmpEvent($session,[string]$eventName,[string]$operation='',[string]$device='',[int]$seconds=15) {
    $until=[DateTime]::UtcNow.AddSeconds($seconds)
    while ([DateTime]::UtcNow -lt $until) {
        for ($i=0;$i -lt $session.events.Count;++$i) {
            $event=$session.events[$i]
            if ($null -eq $event) { continue }
            if ($event.event -cne $eventName) { continue }
            if ($operation) {
                $eventOperation=''
                if ($event.data -and $event.data.PSObject.Properties.Name -contains 'operation') { $eventOperation=[string]$event.data.operation }
                if ($eventOperation -cne $operation) { continue }
            }
            if ($device) {
                $eventDevice=''
                if ($event.data -and $event.data.PSObject.Properties.Name -contains 'device') { $eventDevice=[string]$event.data.device }
                elseif ($event.data -and $event.data.PSObject.Properties.Name -contains 'path') { $eventDevice=[string]$event.data.path.Split('/')[-1] }
                if ($eventDevice -and $eventDevice -cne $device) { continue }
            }
            $session.events[$i]=$null
            return $event
        }
        $session.stream.ReadTimeout=250
        try { $line=$session.reader.ReadLine() }
        catch [System.IO.IOException] { continue }
        if ($null -eq $line) { throw 'QMP closed while waiting for an event.' }
        $reply=$line | ConvertFrom-Json
        if ($reply.PSObject.Properties.Name -contains 'event') { $session.events+=,$reply }
        elseif ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 12) }
    }
    throw "Timed out waiting for QMP event $eventName (operation=$operation, device=$device)."
}

function Get-FreeTcpPort {
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    $listener.Start()
    try { return [int]$listener.LocalEndpoint.Port } finally { $listener.Stop() }
}

function Connect-Qmp($process,[string]$serialLog,[string]$qemuLog,[int]$qmpPort,[string[]]$arguments,[string]$controlPort='') {
    $launch=@{FilePath=$script:Qemu;ArgumentList=$arguments;RedirectStandardError=$qemuLog;PassThru=$true;WorkingDirectory=$script:Root}
    if ($IsWindows) { $launch.WindowStyle='Hidden' }
    $process=Start-Process @launch
    $client=[Net.Sockets.TcpClient]::new()
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        while (!$client.Connected) {
            try { $client.Connect('127.0.0.1',$qmpPort) }
            catch { if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) { throw "QMP connection failed: $(if(Test-Path $qemuLog){Get-Content -LiteralPath $qemuLog -Raw})" }; Start-Sleep -Milliseconds 100 }
        }
        $stream=$client.GetStream(); $stream.ReadTimeout=10000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
        $greeting=$reader.ReadLine()
        if (!$greeting) { throw 'QMP greeting was empty.' }
        $session=@{process=$process;client=$client;stream=$stream;reader=$reader;writer=$writer;events=[Collections.Generic.List[object]]::new();serialLog=$serialLog;qemuLog=$qemuLog;pid=$process.Id;qmpPort=$qmpPort}
        $null=Send-Qmp $session @{execute='qmp_capabilities'}
        if ($controlPort) {
            $controlClient=[Net.Sockets.TcpClient]::new()
            $connectUntil=[DateTime]::UtcNow.AddSeconds(15)
            while (!$controlClient.Connected) {
                try { $controlClient.Connect('127.0.0.1',[int]$controlPort) }
                catch { if ([DateTime]::UtcNow -gt $connectUntil -or $process.HasExited) { throw "Fault-control COM2 connection failed: $(Get-Content -LiteralPath $qemuLog -Raw)" }; Start-Sleep -Milliseconds 100 }
            }
            $session.controlClient=$controlClient
        }
        return $session
    } catch {
        $client.Dispose()
        $process.Refresh()
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force; $process.WaitForExit() }
        throw
    }
}

function Start-WriterQemu([string]$iso,[string]$caseDir,$config) {
    $serialLog=Join-Path $caseDir 'boot-a-serial.log'
    $qemuLog=Join-Path $caseDir 'boot-a-qemu.log'
    $qmpPort=Get-FreeTcpPort; $controlPort=Get-FreeTcpPort
    $targetRelative=[IO.Path]::GetRelativePath($script:Root,[string]$config.target_path).Replace('\','/')
    $configRelative=[IO.Path]::GetRelativePath($script:Root,(Join-Path $caseDir 'blkdebug.ini')).Replace('\','/')
    $file=if ([string]$config.fault_type -in @('backend-write-error','backend-flush-error','backend-readback-error')) { "blkdebug:$configRelative`:$targetRelative" } else { [string]$config.target_path }
    $arguments=@('-machine','q35,i8042=off','-accel','tcg','-m','256M','-smp','1','-display','none','-monitor','none','-no-reboot','-no-shutdown',
        ('-name seyrix-fault-{0}' -f $config.run_id),'-serial',('"file:{0}"' -f $serialLog),'-serial',("tcp:127.0.0.1:{0},server=on,wait=off" -f $controlPort),
        ("-qmp tcp:127.0.0.1:{0},server=on,wait=off" -f $qmpPort),'-cdrom',('"{0}"' -f $iso),'-boot','d','-device','qemu-xhci,id=xhci',
        ('-drive if=none,id=target,format=raw,file="{0}",werror=report,rerror=report' -f $file),
        ('-device usb-storage,id=targetdev,drive=target,bus=xhci.0,port=1,serial={0},logical_block_size={1},physical_block_size={1}' -f $config.usb_serial,$config.sector_size),
        ('-drive if=none,id=second,format=raw,file="{0}",readonly=on' -f (Join-Path $caseDir 'decoy.img')),
        ('-device usb-storage,id=seconddev,drive=second,bus=xhci.0,port=3,serial=DEC-{0},logical_block_size={1},physical_block_size={1}' -f $config.run_id.Substring(0,16),$config.sector_size),
        '-device usb-kbd,id=keys,bus=xhci.0,port=2')
    $process=Connect-Qmp $null $serialLog $qemuLog $qmpPort $arguments $controlPort
    return $process
}

function Start-VerifierQemu([string]$iso,[string]$caseDir,$config,[string]$verifierSerial) {
    $serialLog=Join-Path $caseDir 'boot-b-serial.log'
    $qemuLog=Join-Path $caseDir 'boot-b-qemu.log'
    $qmpPort=Get-FreeTcpPort
    $arguments=@('-machine q35,i8042=off','-accel tcg','-m 256M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',
        ('-name seyrix-verifier-{0}' -f $config.run_id),('-serial "file:{0}"' -f $serialLog),("-qmp tcp:127.0.0.1:{0},server=on,wait=off" -f $qmpPort),
        ('-cdrom "{0}"' -f $iso),'-boot d','-device qemu-xhci,id=xhci',
        ('-drive if=none,id=target,format=raw,file="{0}",readonly=on' -f $config.target_path),
        ('-device usb-storage,id=targetdev,drive=target,bus=xhci.0,port=1,serial={0},logical_block_size={1},physical_block_size={1}' -f $config.usb_serial,$config.sector_size),
        ('-drive if=none,id=second,format=raw,file="{0}",readonly=on' -f (Join-Path $caseDir 'decoy.img')),
        ('-device usb-storage,id=seconddev,drive=second,bus=xhci.0,port=3,serial=DEC-{0},logical_block_size={1},physical_block_size={1}' -f $config.run_id.Substring(0,16),$config.sector_size))
    return Connect-Qmp $null $serialLog $qemuLog $qmpPort $arguments
}

function Send-Confirmation($session,[string]$phrase) {
    $keys=@{' '='spc';'-'='minus';'_'='shift-minus';"`n"='ret'}
    foreach ($character in ($phrase+"`n").ToCharArray()) {
        $key=[string]$character
        if ($keys.ContainsKey($key)) { $key=$keys[$key] }
        $null=Send-Qmp $session @{execute='human-monitor-command';arguments=@{'command-line'="sendkey $key 80"}}
        Start-Sleep -Milliseconds 120
    }
}

function Await-Authorization([string]$path,$process,[int]$seconds=20) {
    $until=[DateTime]::UtcNow.AddSeconds($seconds)
    do {
        $text=Get-SerialText $path
        if ($text.Contains('USB experimental one-time run-bound authorization accepted.')) { return }
        if ($text.Contains('USB experimental confirmation rejected; no write command submitted.')) { throw 'QEMU keyboard authorization was rejected; no storage write was submitted.' }
        $process.Refresh()
        if ($process.HasExited) { throw "QEMU exited before authorization completed: $text" }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $until)
    throw "Timed out waiting for writer authorization: $path"
}

function Parse-WriterResult([string]$text) {
    $matches=[regex]::Matches($text,'USB_WRITE_TRANSACTION_RESULT (\{[^\r\n]+\})')
    if ($matches.Count -ne 1) { throw "Expected exactly one writer transaction result; found $($matches.Count)." }
    return $matches[0].Groups[1].Value | ConvertFrom-Json
}

function Parse-VerifierResult([string]$text) {
    $match=[regex]::Match($text,'USB_REBOOT_VERIFY_RESULT (\{[^\r\n]+\})')
    if (!$match.Success) { throw "No reboot verifier result was emitted: $text" }
    return $match.Groups[1].Value | ConvertFrom-Json
}

function Get-Backend($stats,[string]$device) {
    $backend=@($stats | Where-Object { $_.device -ceq $device } | Select-Object -First 1)
    if ($backend.Count) { return $backend[0] }
    return $null
}

function Stop-QemuSession($session) {
    if (!$session) { return }
    try { $null=Send-Qmp $session @{execute='quit'} } catch { }
    if ($session.ContainsKey('controlClient') -and $session.controlClient) { $session.controlClient.Dispose() }
    $session.client.Dispose()
    if (!$session.process.WaitForExit(30000)) { Stop-Process -Id $session.pid -Force; $session.process.WaitForExit(); throw "QEMU $($session.pid) did not quit cleanly." }
}

function Invoke-Python([string[]]$pythonArgs) {
    $output=& $script:Python @pythonArgs
    if ($LASTEXITCODE -ne 0) { throw "Python fixture command failed: $($pythonArgs -join ' ')" }
    return ($output -join "`n") | ConvertFrom-Json
}

$caseSummaries=@()
foreach ($test in $matrix) {
    $caseDir=Join-Path $script:Root ($test.name+'-'+[guid]::NewGuid().ToString('N'))
    $created=Invoke-Python @($script:Fixture,'create','--directory',$caseDir,'--sector',[string]$test.sector,'--opcode',$test.opcode,'--fault',$test.name)
    $configPath=[IO.Path]::GetFullPath($created.config)
    $manifestPath=[IO.Path]::GetFullPath($created.manifest)
    $config=Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
    $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($manifest.target_original_sha256 -cne $manifest.target_initial_sha256 -or (Get-FileHash -LiteralPath $manifest.target_original_path -Algorithm SHA256).Hash.ToLowerInvariant() -cne $manifest.target_initial_sha256) { throw 'Saved original reference does not match the new disposable image.' }
    $decoyInitial=(Get-FileHash -LiteralPath $created.decoy -Algorithm SHA256).Hash.ToLowerInvariant()
    $preflight=Invoke-Python @($script:QemuFixture,'preflight','--manifest',$manifestPath)
    if ($preflight.status -cne 'PASS' -or !$preflight.regular_file) { throw 'Disposable regular-file preflight failed.' }
    $null=Invoke-Python @($script:RebootFixture,'pack-manifest','--manifest',$manifestPath,'--output',(Join-Path $caseDir 'verifier.bin'))
    & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageWriteExperimental -UsbStorageFaultInjection -UsbWriteRunConfig $configPath -BootCheckpoint 0
    if (!$?) { throw "Fault writer build failed for $($test.name)." }
    $writerIso=Join-Path $script:Build 'usb-write-experimental/seyrix-usb-write-experimental.iso'
    $writer=$null; $verifier=$null; $hostInjection=$null; $writerPid=0; $preInjectionStats=$null
    try {
        $writer=Start-WriterQemu $writerIso $caseDir $config
        $writerPid=$writer.pid
        $null=Await-Serial $writer.serialLog 'USB WRITE EXPERIMENTAL build: no initramfs mount, shell, or syscall initialization.' $writer.process 90
        $null=Await-Serial $writer.serialLog ([string]$config.confirmation) $writer.process 90
        $null=Await-Serial $writer.serialLog 'USB_RUNBOUND_INPUT_ARMED' $writer.process 20
        Send-Confirmation $writer ([string]$config.confirmation)
        Await-Authorization $writer.serialLog $writer.process
        switch ($test.expectedFault) {
            'device_disconnect' {
                $gateMarker="USB_FAULT_GATE_WAIT {`"fault_id`":`"$($config.fault_id)`""
                $null=Await-Serial $writer.serialLog $gateMarker $writer.process 60
                $preInjectionStats=(Send-Qmp $writer @{execute='query-blockstats'}).return
                $preInjectionStats | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $caseDir 'boot-a-pre-injection-blockstats.json') -Encoding ascii
                $null=Send-Qmp $writer @{execute='device_del';arguments=@{id='targetdev'}}
                $hostInjection=Wait-QmpEvent $writer 'DEVICE_DELETED' '' 'targetdev' 20
                $writer.controlClient.GetStream().WriteByte([byte]0xa5)
                $writer.controlClient.GetStream().Flush()
                $faultMarker="USB_FAULT_FIRED {`"fault_id`":`"$($config.fault_id)`""
                $null=Await-Serial $writer.serialLog $faultMarker $writer.process 45
            }
            'block_io_error' {
                $null=Await-Serial $writer.serialLog 'WRITE_OUTCOME_UNKNOWN:' $writer.process 60
                $operation=if ($test.name -eq 'backend-write-error') {'write'} elseif ($test.name -eq 'backend-flush-error') {'flush'} else {'read'}
                $faultStats=(Send-Qmp $writer @{execute='query-blockstats'}).return
                $faultBackend=Get-Backend $faultStats 'target'
                if (!$faultBackend) { throw 'QMP omitted the target backend while checking the injected block fault.' }
                $failedCount=switch ($operation) { 'write' {[long]$faultBackend.stats.failed_wr_operations} 'flush' {[long]$faultBackend.stats.failed_flush_operations} 'read' {[long]$faultBackend.stats.failed_rd_operations} }
                if ($failedCount -lt 1) { throw "QMP block statistics did not independently record the injected $operation failure: $($faultBackend.stats|ConvertTo-Json -Compress)" }
                $hostInjection=@{source='QMP query-blockstats';operation=$operation;failed_operations=$failedCount;backend='target'}
            }
            default {
                $faultMarker="USB_XHCI_FAULT_FIRED {`"fault_id`":`"$($config.fault_id)`""
                $null=Await-Serial $writer.serialLog $faultMarker $writer.process 45
                if ($test.name -eq 'delay-xhci-write-data-completion') {
                    $hostInjection=@{source='host-captured guest UART';event='USB_XHCI_FAULT_FIRED';independent_host_trigger_signal=$false;evidence='guest processed a real QEMU xHCI transfer completion after a bounded delay'}
                } else { $hostInjection=@{source='host-captured guest UART';event='USB_XHCI_FAULT_FIRED';independent_host_trigger_signal=$false;evidence='guest suppressed delivery after a real QEMU xHCI transfer completion'} }
            }
        }
        $expectedResult=if ($test.expectedWriter -eq 'PATTERN_VERIFIED') {'USB_WRITE_PASS: exact pattern readback verified'} else {'WRITE_OUTCOME_UNKNOWN:'}
        $null=Await-Serial $writer.serialLog $expectedResult $writer.process 90
        $writerText=Get-SerialText $writer.serialLog
        $writerResult=Parse-WriterResult $writerText
        $quarantineMatch=[regex]::Match($writerText,'USB_XHCI_QUARANTINE_RESULT (\{[^\r\n]+\})')
        $dmaPagesMatch=[regex]::Match($writerText,'USB_XHCI_DMA_PAGES_RETAINED: 0x([0-9a-fA-F]+)')
        $dmaPageCount=if($dmaPagesMatch.Success){[Convert]::ToInt64($dmaPagesMatch.Groups[1].Value,16)}else{0}
        $quarantineEvidence=[ordered]@{
            interrupts_masked=[bool]$writerResult.interrupts_masked; halt_requested=[bool]$writerResult.halt_requested
            halt_confirmed=[bool]$writerResult.halt_confirmed; pci_bus_master_disabled=[bool]$writerResult.pci_bus_master_disabled
            dma_resources_retained=($dmaPageCount -gt 0); dma_page_count=$dmaPageCount
            controller_submissions_blocked=$false; device_slots_invalidated=$false
        }
        if($quarantineMatch.Success){
            $quarantineEvent=$quarantineMatch.Groups[1].Value|ConvertFrom-Json
            $quarantineEvidence.dma_resources_retained=[bool]$quarantineEvent.dma_resources_retained
            $quarantineEvidence.controller_submissions_blocked=[bool]$quarantineEvent.controller_submissions_blocked
            $quarantineEvidence.device_slots_invalidated=[bool]$quarantineEvent.device_slots_invalidated
        }
        $writerStats=(Send-Qmp $writer @{execute='query-blockstats'}).return
        $writerStats | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $caseDir 'boot-a-blockstats.json') -Encoding ascii
        $targetStats=Get-Backend $writerStats 'target'
        if (!$targetStats -and $preInjectionStats) { $targetStats=Get-Backend $preInjectionStats 'target' }
        $decoyStats=Get-Backend $writerStats 'second'
        if (!$decoyStats -and $preInjectionStats) { $decoyStats=Get-Backend $preInjectionStats 'second' }
        if (!$targetStats -or !$decoyStats) { throw 'QMP did not report both disposable USB backends.' }
        $flushAttempts=[long]$targetStats.stats.flush_operations+[long]$targetStats.stats.failed_flush_operations
        $writeAttempts=[long]$targetStats.stats.wr_operations+[long]$targetStats.stats.failed_wr_operations
        if ($flushAttempts -ne $test.expectedFlushes) { throw "Unexpected Boot A flush-attempt count: $($targetStats.stats|ConvertTo-Json -Compress)" }
        if ($writeAttempts -ne $test.expectedWrites) { throw "QMP recorded $writeAttempts write attempts; expected exactly $($test.expectedWrites), so retries/extra writes fail the case: $($targetStats.stats|ConvertTo-Json -Compress)" }
        if ([long]$decoyStats.stats.wr_operations -ne 0 -or [long]$decoyStats.stats.failed_wr_operations -ne 0 -or [long]$decoyStats.stats.wr_bytes -ne 0 -or [long]$decoyStats.stats.flush_operations -ne 0 -or [long]$decoyStats.stats.failed_flush_operations -ne 0) { throw 'The read-only decoy backend recorded a write or flush attempt.' }
        if ($writerResult.result -cne $test.expectedWriter) { throw "Unexpected writer transaction state: $($writerResult|ConvertTo-Json -Compress)" }
        if ($test.name -eq 'backend-readback-error' -and ($writerResult.transport_outcome -cne 'bot_protocol_error' -or $writerResult.transport_stage -cne 'readback_csw')) { throw "The readback transport fault did not reach the expected guest path: $($writerResult|ConvertTo-Json -Compress)" }
        if ($test.expectedWriter -eq 'WRITE_OUTCOME_UNKNOWN' -and (!$writerResult.lease_frozen -or $writerResult.lease_released)) { throw 'An uncertain writer result did not freeze and retain its lease.' }
        if ([bool]$writerResult.dma_quarantined -ne [bool]$test.expectedQuarantine) { throw 'xHCI DMA quarantine state differs from the scenario expectation.' }
        if ($test.expectedQuarantine -and (!$writerResult.controller_failed -or !$quarantineEvidence.interrupts_masked -or !$quarantineEvidence.halt_requested -or !$quarantineEvidence.halt_confirmed -or !$quarantineEvidence.pci_bus_master_disabled -or !$quarantineMatch.Success -or !$dmaPagesMatch.Success -or $dmaPageCount -le 0 -or !$quarantineEvidence.controller_submissions_blocked -or !$quarantineEvidence.device_slots_invalidated)) { throw "xHCI timeout containment evidence is incomplete: result=$($writerResult|ConvertTo-Json -Compress) quarantine=$($quarantineEvidence|ConvertTo-Json -Compress)" }
        $faultFired=$null -ne $hostInjection
        if ($test.expectedFault -eq 'device_disconnect') { $faultFired=$faultFired -and $writerResult.fault_gate_fired }
        elseif ($test.expectedFault -eq 'block_io_error' -and $test.name -eq 'backend-readback-error') { $faultFired=$faultFired -and $writerResult.transport_outcome -ceq 'bot_protocol_error' -and $writerResult.transport_stage -ceq 'readback_csw' }
        elseif ($test.expectedFault -eq 'block_io_error') { $faultFired=$faultFired -and $writerResult.fault_device_error_observed }
        else { $faultFired=$faultFired -and $writerResult.fault_event_fired }
        if (!$faultFired) { throw 'Fault was configured but host and guest evidence do not prove that it fired.' }
        Stop-QemuSession $writer; $writer=$null

        $mediaState=$test.expectedMedia
        $writerWhole=Invoke-Python @($script:RebootFixture,'verify-whole-image','--manifest',$manifestPath,'--phase','after-boot-a','--state',$mediaState)
        if ($writerWhole.status -cne 'PASS' -or !$writerWhole.whole_image_byte_for_byte_match -or !$writerWhole.only_declared_scratch_interval_changed) { throw 'Boot A whole-image integrity check failed.' }
        $decoyAfter=(Get-FileHash -LiteralPath $created.decoy -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($decoyAfter -cne $decoyInitial) { throw 'Decoy image bytes changed during Boot A.' }

        & "$PSScriptRoot/../scripts/Build.ps1" -UsbStorageRebootVerifier -UsbVerifierManifest (Join-Path $caseDir 'verifier.bin') -BootCheckpoint 0
        if (!$?) { throw "Read-only verifier build failed for $($test.name)." }
        $verifierIso=Join-Path $script:Build 'usb-storage-reboot-verifier/seyrix-usb-storage-reboot-verifier.iso'
        $verifier=Start-VerifierQemu $verifierIso $caseDir $config (Join-Path $caseDir 'boot-b-serial.log')
        $verifierPid=$verifier.pid
        $null=Await-Serial $verifier.serialLog 'USB_REBOOT_VERIFY_RESULT {' $verifier.process 90
        $verifierResult=Parse-VerifierResult (Get-SerialText $verifier.serialLog)
        $expectedClassification=if ($mediaState -eq 'pattern') {'EXPECTED_PATTERN'} else {'ORIGINAL_SNAPSHOT'}
        if ($verifierResult.classification -cne $expectedClassification) { throw "Fresh verifier observed $($verifierResult.classification), expected $expectedClassification." }
        $verifierStats=(Send-Qmp $verifier @{execute='query-blockstats'}).return
        $verifierStats | ConvertTo-Json -Depth 24 | Set-Content -LiteralPath (Join-Path $caseDir 'boot-b-blockstats.json') -Encoding ascii
        foreach ($backend in @($verifierStats | Where-Object { $_.device -in @('target','second') })) {
            if ([long]$backend.stats.wr_operations -ne 0 -or [long]$backend.stats.failed_wr_operations -ne 0 -or [long]$backend.stats.wr_bytes -ne 0 -or [long]$backend.stats.flush_operations -ne 0 -or [long]$backend.stats.failed_flush_operations -ne 0) { throw "Read-only verifier attempted a write or flush: $($backend.device)" }
        }
        Stop-QemuSession $verifier; $verifier=$null
        $verifierWhole=Invoke-Python @($script:RebootFixture,'verify-whole-image','--manifest',$manifestPath,'--phase','after-boot-b','--state',$mediaState)
        if ($verifierWhole.status -cne 'PASS' -or !$verifierWhole.whole_image_byte_for_byte_match -or !$verifierWhole.only_declared_scratch_interval_changed) { throw 'Boot B whole-image integrity check failed.' }
        $decoyFinal=(Get-FileHash -LiteralPath $created.decoy -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($decoyFinal -cne $decoyInitial) { throw 'Decoy image bytes changed during Boot B.' }
        $summary=[ordered]@{
            test_id=$config.run_id; fault_id=$config.fault_id; fault_type=$test.name
            target_operation=$(if([int]$config.write_opcode -eq 42){'WRITE(10)'}else{'WRITE(16)'})
            scratch_lba=[long]$config.scratch_lba; scratch_count=[long]$config.scratch_count; logical_sector_bytes=[int]$config.sector_size
            fault_injection_point=$config.fault_point
            fault_injection_boundary=$config.fault_injection_boundary; fault_fired=$faultFired; fault_host_evidence=$hostInjection
            guest_transport_outcome=$writerResult.transport_outcome; guest_transport_stage=$writerResult.transport_stage
            writer_transaction_state=$writerResult.result; lease_state=$(if($writerResult.lease_frozen){'FROZEN'}elseif($writerResult.lease_released){'RELEASED'}else{'HELD'})
            dma_quarantine_state=$(if($writerResult.dma_quarantined){'QUARANTINED'}else{'NOT_QUARANTINED'})
            dma_quarantine_evidence=$quarantineEvidence
            qmp_block_statistics=@{boot_a_target=$targetStats;boot_a_decoy=$decoyStats;boot_b=$verifierStats}
            reboot_verifier_classification=$verifierResult.classification
            whole_image_integrity=@{boot_a=$writerWhole.whole_image_byte_for_byte_match;boot_b=$verifierWhole.whole_image_byte_for_byte_match;only_scratch_changed=$writerWhole.only_declared_scratch_interval_changed -and $verifierWhole.only_declared_scratch_interval_changed;original_sha256=$manifest.target_original_sha256}
            decoy_image_unchanged=($decoyInitial -ceq $decoyFinal);boot_a_pid=$writerPid;boot_b_pid=$verifierPid
            status='PASS'
        }
        $summary | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath (Join-Path $caseDir 'fault-result.json') -Encoding ascii
        $caseSummaries+=,$summary
        Write-Host "PASS: $($test.name) ($($config.fault_point), $($verifierResult.classification))"
    } catch {
        if ($writer) { try { Stop-QemuSession $writer } catch { } }
        if ($verifier) { try { Stop-QemuSession $verifier } catch { } }
        throw
    }
}
$caseSummaries | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath (Join-Path $script:Root 'results.json') -Encoding ascii
Write-Host "PASS: $($caseSummaries.Count) deterministic QEMU fault cases; writer state, fault evidence, fresh read-only verification, whole-image bytes, decoy isolation and DMA containment recorded."
