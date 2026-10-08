param([string[]]$Cases=@('accepted','renumbered','unconfirmed','wrong-phrase','wrong-serial','wrong-wwn','absent-wwn','wrong-port','wrong-controller','wrong-model','wrong-capacity','duplicate-identity','write-error','discovery-only'))
. "$PSScriptRoot/../scripts/Common.ps1"
$dir=Join-Path $script:Build 'verification/physical-phase7d'
New-Item -ItemType Directory -Force -Path $dir | Out-Null
# Synthetic identifiers only; never put this fixture policy in the hardware artifact.
& "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0 -PhysicalStorageWriteTest -PhysicalStorageWriteConfirmation 'PATRIOT BURST DESTRUCTIVE WRITE TEST' -PhysicalStorageWriteSerial TEST-EXACT-SERIAL -PhysicalStorageWriteWwn 0x500123456789abcd -PhysicalStorageWriteController 0000:00:1f.2 -PhysicalStorageWritePort 1
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
$artifact=Join-Path $dir 'pinned-uefi.img'
Copy-Item -LiteralPath (Join-Path $script:Build 'seyrix-usb.img') -Destination $artifact -Force
$qemu=Get-Qemu; $img=Join-Path (Split-Path $qemu) 'qemu-img.exe'; $io=Join-Path (Split-Path $qemu) 'qemu-io.exe'
$base=Join-Path $dir 'original.qcow2'; $protected=Join-Path $dir 'protected.qcow2'
Invoke-Tool $img @('create','-f','qcow2',$base,[string](468862128L*512L))
Invoke-Tool $io @('-f','qcow2','-c',"write -P 0x69 $(468861000L*512L) 16384",$base)
Invoke-Tool $img @('create','-f','qcow2',$protected,'4194304')
$protectedHash=(Get-FileHash -LiteralPath $protected).Hash
$firmware=Get-UefiFirmware
function Qmp($command,$arguments=@{}) {
    $writer.WriteLine((@{execute=$command;arguments=$arguments}|ConvertTo-Json -Depth 8 -Compress)); $writer.Flush()
    do { $line=$reader.ReadLine(); if (!$line) {throw 'QMP closed'}; $reply=$line|ConvertFrom-Json } while (!$reply.PSObject.Properties['return'] -and !$reply.PSObject.Properties['error'])
    if ($reply.PSObject.Properties['error']) {throw $line}; return $reply.return
}
function Check-NoOtherIo($stats,[bool]$zeroTarget) {
    foreach ($entry in $stats) {
        if ($entry.device -in @('target','protected','boot','nprotected','vprotected')) {
            if ($entry.device -ne 'target' -or $zeroTarget) {
                if ($entry.stats.wr_bytes -ne 0 -or $entry.stats.flush_operations -ne 0) {throw "Unexpected write/flush: $($entry.device)"}
            }
        }
    }
}
foreach ($case in $Cases) {
    $overlay=Join-Path $dir "$case.qcow2"
    Invoke-Tool $img @('create','-f','qcow2','-F','qcow2','-b',$base,$overlay)
    if ($case -eq 'wrong-capacity') {Invoke-Tool $img @('resize',$overlay,[string](468862129L*512L))}
    $serial=Join-Path $dir "$case-serial.log"; if (Test-Path -LiteralPath $serial) {Remove-Item -LiteralPath $serial}
    $vars=Join-Path $dir "$case-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $model=if ($case -eq 'wrong-model') {'TOSHIBA HDWD120'} else {'Patriot Burst'}
    $ataSerial=if ($case -eq 'wrong-serial') {'OTHER-SERIAL'} else {'TEST-EXACT-SERIAL'}
    $wwn=if ($case -eq 'wrong-wwn') {'0x500123456789abce'} elseif ($case -eq 'absent-wwn') {'0'} else {'0x500123456789abcd'}
    $port=if ($case -eq 'wrong-port') {2} else {1}
    $bus=if ($case -eq 'wrong-controller') {'otherahci.1'} else {"ide.$port"}
    $bootImage=if ($case -eq 'discovery-only') {Join-Path $script:Build 'physical-phase7d/seyrix-patriot-burst-write-acceptance-uefi.img'} else {$artifact}
    $sector=512 # QEMU IDE requires 512; physical 4096 mismatch is covered in AhciHost.
    $targetDrive=if ($case -eq 'write-error') {
        "-drive if=none,id=target,format=qcow2,file.driver=blkdebug,file.image.driver=file,file.image.filename=`"$overlay`",file.inject-error.0.event=write_aio,file.inject-error.0.errno=5,file.inject-error.0.once=on,file.inject-error.0.immediately=on"
    } else { "-drive if=none,id=target,format=qcow2,file=`"$overlay`"" }
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $qmpPort=$listener.LocalEndpoint.Port; $listener.Stop()
    $args=@('-machine q35','-accel tcg','-m 512M','-display none','-monitor none','-no-reboot','-no-shutdown',"-qmp tcp:127.0.0.1:$qmpPort,server=on,wait=off",
        "-serial `"file:$serial`"","-drive if=pflash,format=raw,readonly=on,file=`"$($firmware.Code)`"","-drive if=pflash,format=raw,file=`"$vars`"",
        '-device qemu-xhci,id=bootusb','-device usb-kbd,bus=bootusb.0',"-drive if=none,id=boot,format=raw,readonly=on,file=`"$bootImage`"",'-device usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
        $targetDrive,
        "-device `"ide-hd,drive=target,bus=$bus,model=$model,serial=$ataSerial,wwn=$wwn,logical_block_size=$sector,physical_block_size=$sector,discard_granularity=$sector`"",
        "-drive if=none,id=nprotected,format=qcow2,readonly=on,file=`"$protected`"",'-device nvme,drive=nprotected,serial=WINDOWS-PROTECTED',
        "-drive if=none,id=vprotected,format=qcow2,readonly=on,file=`"$protected`"",'-device virtio-blk-pci,disable-legacy=on,drive=vprotected')
    if ($case -eq 'wrong-controller') {$args=@('-device ich9-ahci,id=otherahci,addr=4')+$args}
    if ($case -eq 'duplicate-identity') {
        $duplicate=Join-Path $dir 'duplicate-second.qcow2'
        Invoke-Tool $img @('create','-f','qcow2','-F','qcow2','-b',$base,$duplicate)
        $args+=@("-drive if=none,id=protected,format=qcow2,file=`"$duplicate`"",'-device "ide-hd,drive=protected,bus=ide.0,model=Patriot Burst,serial=TEST-EXACT-SERIAL,wwn=0x500123456789abcd"')
    } elseif ($case -ne 'renumbered') {$args+=@("-drive if=none,id=protected,format=qcow2,file=`"$protected`"",'-device "ide-hd,drive=protected,bus=ide.0,model=TOSHIBA HDWD120"')}
    $process=Start-Process -FilePath $qemu -ArgumentList $args -RedirectStandardError (Join-Path $dir "$case-qemu.log") -WindowStyle Hidden -PassThru
    $client=$null
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(50)
        do {
            $output=if (Test-Path -LiteralPath $serial) {''+(Get-Content -LiteralPath $serial -Raw)} else {''}
            if ($output -match 'Type exactly:|PHYSICAL WRITE TEST REFUSED') {break}
            if ($output -match 'PANIC|Unhandled kernel exception' -or $process.HasExited -or [DateTime]::UtcNow -gt $deadline) {throw "Rehearsal $case failed: $output $(Get-Content (Join-Path $dir "$case-qemu.log") -Raw)"}
            Start-Sleep -Milliseconds 100
        } while ($true)
        $client=[Net.Sockets.TcpClient]::new('127.0.0.1',$qmpPort); $stream=$client.GetStream(); $stream.ReadTimeout=5000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $null=$reader.ReadLine(); $null=Qmp 'qmp_capabilities'
        Check-NoOtherIo (Qmp 'query-blockstats') $true
        if ($case -in @('accepted','renumbered','wrong-phrase','unconfirmed','write-error')) {
            if (!$output.Contains('Type exactly:')) {throw "Expected confirmation prompt: $output"}
            Start-Sleep -Milliseconds 400
            Check-NoOtherIo (Qmp 'query-blockstats') $true
            if ($output.Contains('PHYSICAL WRITE TEST PASS')) {throw 'Automatic test start'}
            if ($case -ne 'unconfirmed') {
                $phrase=if ($case -eq 'wrong-phrase') {'WRONG'} else {'PATRIOT BURST DESTRUCTIVE WRITE TEST'}
                foreach ($ch in $phrase.ToCharArray()) {
                    $key=if ($ch -eq ' ') {'spc'} else {'shift-'+[char]::ToLowerInvariant($ch)}
                    $null=Qmp 'human-monitor-command' @{'command-line'="sendkey $key 20"}; Start-Sleep -Milliseconds 50
                }
                $null=Qmp 'human-monitor-command' @{'command-line'='sendkey ret 20'}
                do {
                    $output=''+(Get-Content -LiteralPath $serial -Raw)
                    if ($output -match 'PHYSICAL WRITE TEST PASS|PHYSICAL WRITE TEST REFUSED|PHYSICAL/SCRATCH WRITE TEST STOPPED') {break}
                    if ($output -match 'PANIC|Unhandled kernel exception' -or [DateTime]::UtcNow -gt $deadline) {throw "Confirmation failed: $output"}
                    Start-Sleep -Milliseconds 100
                } while ($true)
                if ($case -in @('accepted','renumbered')) {
                    if (!$output.Contains('PHYSICAL WRITE TEST PASS -- ORIGINAL DATA RESTORED')) {throw $output}
                    if (!$output.Contains('WWN: 0x500123456789abcd')) {throw 'WWN display truncated'}
                    if ($case -eq 'renumbered' -and !$output.Contains('Device (display only): sata0')) {throw 'Enumeration change not exercised'}
                } elseif ($case -eq 'wrong-phrase' -and !$output.Contains('CONFIRMATION MISMATCH')) {throw $output}
                elseif ($case -eq 'write-error' -and !$output.Contains('WRITE OUTCOME UNKNOWN')) {throw 'Injected backing write failure not surfaced'}
            }
        } else {
            if (!$output.Contains('PHYSICAL WRITE TEST REFUSED')) {throw "Identity mismatch permitted: $output"}
        }
        $stats=Qmp 'query-blockstats'; Check-NoOtherIo $stats ($case -notin @('accepted','renumbered','write-error'))
        $targetStats=($stats|Where-Object device -eq 'target').stats
        if ($case -in @('accepted','renumbered') -and ($targetStats.wr_bytes -ne 49152 -or $targetStats.flush_operations -ne 3)) {throw "Wrong target write/flush count: $($targetStats|ConvertTo-Json -Compress)"}
        if ($case -eq 'write-error' -and ($targetStats.flush_operations -ne 0 -or $targetStats.failed_wr_operations -ne 1)) {throw 'Ambiguous failure retried or flushed'}
        $stats|ConvertTo-Json -Depth 8|Set-Content (Join-Path $dir "$case-blockstats.json")
    } finally {if ($client) {$client.Dispose()}; if (!$process.HasExited) {Stop-Process -Id $process.Id -Force}; $process.WaitForExit()}
    Invoke-Tool $img @('compare','-f','qcow2','-F','qcow2',$base,$overlay)
    if ((Get-FileHash -LiteralPath $protected).Hash -ne $protectedHash) {throw 'Protected fixture changed'}
    Write-Host "PASS: $case; logical bytes unchanged/restored, all protected write/flush counts zero."
}
