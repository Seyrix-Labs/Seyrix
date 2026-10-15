param([Parameter(Mandatory=$true)][string]$ArtifactDirectory,[ValidateSet('Absent','Clear','Overlap','Corrupt','Mismatch','Unknown','Signatures')][string]$Layout='Absent',[switch]$PartitionPreflight,[switch]$DuplicateIdentity,[switch]$UsbKeyboard,[switch]$ExactTopology,[switch]$RawSerialAudit,[switch]$SerialMismatch)
. "$PSScriptRoot/../scripts/Common.ps1"
$artifact=Join-Path $ArtifactDirectory $(if ($PartitionPreflight) {'seyrix-phase7d-partition-preflight-uefi.img'} elseif ($RawSerialAudit) {'seyrix-phase7d-raw-serial-diagnostic-uefi.img'} else {'seyrix-phase7d-optimized-auth-diagnostic-uefi.img'})
$map=Get-Content -LiteralPath (Join-Path $ArtifactDirectory 'kernel.map') -Raw
if ($map -match '\b(block_write|block_flush|block_set_writable|block_physical_authorize|block_physical_disarm|tty_physical_confirmation|ahci_physical_writetest|write_blocks|flush_blocks|storage_write_scratch|nvme_init|virtio_block_init|usb_bot_command|storage_write|storage_flush|configure_storage)\b') { throw 'Writable/backend symbol in identity artifact.' }
$dir=Join-Path $ArtifactDirectory $(if ($DuplicateIdentity) {if ($ExactTopology) {'verification-exact-duplicate'} else {'verification-duplicate'}} elseif ($SerialMismatch) {'verification-serial-mismatch'} elseif ($ExactTopology) {'verification-exact'} elseif ($UsbKeyboard) {'verification-usb'} else {'verification'}); New-Item -ItemType Directory -Force -Path $dir | Out-Null
if ($Layout -ne 'Absent') {$dir=Join-Path $dir ('layout-'+$Layout);New-Item -ItemType Directory -Force -Path $dir | Out-Null}
$qemu=Get-Qemu; $img=Join-Path (Split-Path $qemu) 'qemu-img.exe'
$patriot=Join-Path $dir 'patriot.qcow2'; $toshiba=Join-Path $dir 'toshiba.qcow2'
Invoke-Tool $img @('create','-f','qcow2',$patriot,[string](468862128L*512L)); Invoke-Tool $img @('create','-f','qcow2',$toshiba,'4194304')
if ($Layout -ne 'Absent') {
    if (!$PartitionPreflight -or !$ExactTopology -or $DuplicateIdentity -or $SerialMismatch) {throw 'Layout fixtures require exact unique preflight'}
    $python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {(Get-Command python.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source}
    Invoke-Tool $python @("$PSScriptRoot/partition_preflight_fixture.py",'--qemu-io',(Join-Path (Split-Path $qemu) 'qemu-io.exe'),'--disk',$patriot,'--layout',$Layout)
}
$before=@((Get-FileHash -LiteralPath $patriot).Hash,(Get-FileHash -LiteralPath $toshiba).Hash)
$firmware=Get-UefiFirmware; $vars=Join-Path $dir 'vars.fd'; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
$serial=Join-Path $dir 'serial.log'; if (Test-Path -LiteralPath $serial) {Remove-Item -LiteralPath $serial}
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$args=@('-machine q35','-accel tcg','-m 512M','-display none','-monitor none','-no-reboot','-no-shutdown',"-qmp tcp:127.0.0.1:$port,server=on,wait=off",
    "-serial `"file:$serial`"","-drive if=pflash,format=raw,readonly=on,file=`"$($firmware.Code)`"","-drive if=pflash,format=raw,file=`"$vars`"",
    '-device qemu-xhci,id=bootusb',"-drive if=none,id=boot,format=raw,readonly=on,file=`"$artifact`"",'-device usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
    "-drive if=none,id=toshiba,format=qcow2,file=`"$toshiba`"",'-device "ide-hd,drive=toshiba,bus=ide.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED"',
    "-drive if=none,id=patriot,format=qcow2,file=`"$patriot`"",'-device "ide-hd,drive=patriot,bus=ide.4,model=Patriot Burst,serial=7FEF070A0C0800285881,wwn=0"',
    "-drive if=none,id=windows,format=qcow2,readonly=on,file=`"$toshiba`"",'-device nvme,drive=windows,serial=WINDOWS-PROTECTED')
if ($DuplicateIdentity) {
    $duplicate=Join-Path $dir 'duplicate.qcow2'
    Invoke-Tool $img @('create','-f','qcow2',$duplicate,[string](468862128L*512L))
    $duplicateHash=(Get-FileHash -LiteralPath $duplicate).Hash
    $args+=@("-drive if=none,id=duplicate,format=qcow2,file=`"$duplicate`"",'-device "ide-hd,drive=duplicate,bus=ide.1,model=Patriot Burst,serial=7FEF070A0C0800285881,wwn=0"')
}
if ($ExactTopology) {
    $args = @('-device pci-bridge,id=bridge1,chassis_nr=1,bus=pcie.0,addr=4', '-device pci-bridge,id=bridge2,chassis_nr=2,bus=bridge1,addr=1', '-device pci-testdev,bus=bridge2,addr=0,multifunction=on', '-device ich9-ahci,id=targetahci,bus=bridge2,addr=0.1') + $args
    $args=@($args | ForEach-Object {$_ -replace 'bus=ide\.', 'bus=targetahci.'})
}
if ($SerialMismatch) {$args=@($args | ForEach-Object {$_ -replace 'serial=7FEF070A0C0800285881','serial=7FEE070A0C0800285881'})}
if ($UsbKeyboard) { $args[0]='-machine q35,i8042=off'; $args += '-device usb-kbd,bus=bootusb.0' }
$process=Start-Process -FilePath $qemu -ArgumentList $args -RedirectStandardError (Join-Path $dir 'qemu.log') -WindowStyle Hidden -PassThru
$client=$null
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(45)
    do {
        $output=if (Test-Path -LiteralPath $serial) {''+(Get-Content -LiteralPath $serial -Raw)} else {''}
        if ($output.Contains('AUTHORIZATION REPORT COMPLETE -- NO WRITE OR FLUSH; REVIEW READY')) {break}
        if ($output -match 'PANIC|Unhandled kernel exception' -or $process.HasExited -or [DateTime]::UtcNow -gt $deadline) {throw "Identity boot failed: $output"}
        Start-Sleep -Milliseconds 100
    } while ($true)
    foreach ($expected in @('Device (display only): sata0','Model: expected [Patriot Burst] observed [TOSHIBA HDWD120] FAIL','Device (display only): sata1','Model: expected [Patriot Burst] observed [Patriot Burst] PASS','Model length: expected [13] observed [13] PASS',$(if ($SerialMismatch) {'Serial: expected [7FEF070A0C0800285881] observed [7FEE070A0C0800285881] FAIL'} else {'Serial: expected [7FEF070A0C0800285881] observed [7FEF070A0C0800285881] PASS'}),'Serial length: expected [20] observed [20] PASS','WWN advertised: expected [no] observed [no] PASS','Sector count: expected [468862128] observed [468862128] PASS','Logical sector size: expected [512] observed [512] PASS',$(if ($ExactTopology) {'PCI: expected [0000:02:00.1] observed [0000:02:00.1] PASS'} else {'PCI: expected [0000:02:00.1] observed [0000:00:1f.2] FAIL'}),'AHCI port: expected [4] observed [4] PASS','Port failed: expected [no] observed [no] PASS','Controller failed: expected [no] observed [no] PASS','Block registered: expected [yes] observed [yes] PASS','Block offline: expected [no] observed [no] PASS','Block writable: expected [yes] observed [yes] PASS','Block flushable: expected [yes] observed [yes] PASS','FLUSH CACHE EXT: expected [yes] observed [yes] PASS','complete_match = false',('complete_match_count = '+$(if ($SerialMismatch) {0} elseif ($DuplicateIdentity) {2} else {1})))) {if (!$output.Contains($expected)) {throw "Missing authorization field: $expected"}}
    if ($ExactTopology -and !$SerialMismatch -and !$output.Contains('complete_match = true')) {throw 'Exact topology identity did not match'}
    $combined=if ($ExactTopology -and !$DuplicateIdentity -and !$SerialMismatch) {'yes] PASS'} else {'no] FAIL'}
    if (!$output.Contains('Combined authorization: expected [yes] observed ['+$combined)) {throw 'Wrong combined authorization'}
    if ($PartitionPreflight -and !$output.Contains('PREFLIGHT COMPLETE -- ZERO WRITE/FLUSH; NO CONFIRMATION OR ACCEPTANCE MODE')) {throw 'Preflight did not complete'}
    if ($PartitionPreflight -and $ExactTopology -and !$DuplicateIdentity -and !$SerialMismatch) {
        $clear=$Layout -in @('Clear','Unknown','Signatures')
        $wanted=if ($clear) {'GPT structural clearance PASS'} else {'GPT structural clearance FAIL'}
        $ownership=if ($clear) {'SCRATCH APPROVAL PENDING'} else {'SCRATCH APPROVAL REJECTED'}
        if (!$output.Contains($wanted) -or !$output.Contains($ownership)) {throw 'Wrong structural scratch audit result'}
        if ($clear) {
            $flags=if ($Layout -eq 'Signatures') {7} else {0}
            $content=if ($Layout -eq 'Clear') {'ZERO; ownership still unknown.'} else {'NONZERO; unknown ownership.'}
            if (!$output.Contains("Bounded signature flags (FS=1 RAID=2 LVM=4): $flags") -or !$output.Contains("Scratch content: $content")) {throw 'Wrong bounded ownership evidence'}
        }
    }
    if ($output.Contains('Type exactly:') -or $output.Contains('DESTRUCTIVE WRITE TEST')) {throw 'Confirmation/destructive mode entered'}
    foreach ($audit in @('SERIAL BYTE AUDIT -- SAME PRODUCTION COMPARISON','Buffer capacities expected/observed: 21/21','Terminating-NUL index expected/observed: 20/20','Expected serial bytes (index:hex','Observed canonical serial bytes (index:hex','20:00','Loop stop serial[n]==observed[n]')) {if (!$output.Contains($audit)) {throw "Missing byte audit: $audit"}}
    if ($RawSerialAudit) {
        foreach ($field in @('RAW ATA IDENTIFY SERIAL AUDIT -- OPCODE 0xEC','Raw DMA bytes at offsets 20-39',$(if ($SerialMismatch) {'0:46 1:37 2:45 3:45'} else {'0:46 1:37 2:46 3:45'}),'Word-swapped bytes before normalization','Raw/canonical consistency: expected [yes] observed [yes] PASS',$(if ($SerialMismatch) {'Canonical serial from frozen raw reparse: [7FEE070A0C0800285881]'} else {'Canonical serial from frozen raw reparse: [7FEF070A0C0800285881]'}))) {if (!$output.Contains($field)) {throw "Missing raw audit: $field"}}
    }
    $client=[Net.Sockets.TcpClient]::new('127.0.0.1',$port); $stream=$client.GetStream(); $stream.ReadTimeout=5000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $null=$reader.ReadLine()
    foreach ($command in @('qmp_capabilities','query-blockstats')) {
        $writer.WriteLine((@{execute=$command}|ConvertTo-Json -Compress)); $writer.Flush()
        do {$reply=$reader.ReadLine()|ConvertFrom-Json} while (!$reply.PSObject.Properties['return'] -and !$reply.PSObject.Properties['error'])
        if ($reply.PSObject.Properties['error']) {throw 'QMP failed'}
    }
    $blockstats=$reply.return
    function Invoke-Qmp([string]$Name,$Arguments=@{}) {
        $writer.WriteLine((@{execute=$Name;arguments=$Arguments}|ConvertTo-Json -Compress -Depth 6)); $writer.Flush()
        do {$r=$reader.ReadLine()|ConvertFrom-Json} while (!$r.PSObject.Properties['return'] -and !$r.PSObject.Properties['error'])
        if ($r.PSObject.Properties['error']) {throw "QMP failed: $Name"}; return $r.return
    }
    function Capture([string]$Name) {
        $path=Join-Path $dir "$Name.ppm"
        $null=Invoke-Qmp 'screendump' @{filename=$path}
        return (Get-FileHash -LiteralPath $path).Hash
    }
    function Key([string]$Name) {
        $null=Invoke-Qmp 'human-monitor-command' @{'command-line'="sendkey $Name 50"}
        Start-Sleep -Milliseconds 500
    }
    Start-Sleep -Seconds 2
    $live=Capture 'live'; Key 'pgup'; $up=Capture 'pageup'
    if ($up -eq $live) {throw 'Page Up did not navigate after report'}
    Key 'pgdn'; if ((Capture 'pagedown') -ne $live) {throw 'Page Down did not restore newest page'}
    Key 'pgup'; Key 'end'; if ((Capture 'end') -ne $live) {throw 'End did not restore report'}
    Key 'a'; Key 'ret'; if ((Capture 'ignored-input') -ne $live) {throw 'Character input changed report'}
    $idleDeadline=[DateTime]::UtcNow.AddSeconds(5)
    do {
        $regs=Invoke-Qmp 'human-monitor-command' @{'command-line'='info registers'}
        $enabled=$regs -match '(?:RFL|EFL)=([0-9a-f]+)' -and ([Convert]::ToUInt64($Matches[1],16) -band 512) -ne 0
        if ($enabled -and $regs -match 'HLT=1') {break}
        if ([DateTime]::UtcNow -gt $idleDeadline) {throw 'Review did not reach IRQ-enabled idle'}
        Start-Sleep -Milliseconds 100
    } while ($true)
    $regs | Set-Content (Join-Path $dir 'review-registers.txt')
    $reply= [pscustomobject]@{return=(Invoke-Qmp 'query-blockstats')}
    foreach ($entry in $reply.return) {if ($entry.device -in @('patriot','toshiba','windows','boot','duplicate') -and ($entry.stats.wr_bytes -ne 0 -or $entry.stats.wr_operations -ne 0 -or $entry.stats.flush_operations -ne 0)) {throw "Identity mode issued write/flush: $($entry.device)"}}
    if ($PartitionPreflight) {
        foreach ($entry in $reply.return) {
            if ($entry.device -in @('toshiba','windows','duplicate') -and $entry.stats.rd_operations -ne 0) {throw 'Preflight read protected disk'}
            if ($entry.device -eq 'patriot') {
                $shouldRead=$ExactTopology -and !$DuplicateIdentity -and !$SerialMismatch
                if (($entry.stats.rd_operations -gt 0) -ne $shouldRead) {throw 'Wrong exact-target read gating'}
            }
        }
    }
    $reply.return|ConvertTo-Json -Depth 8|Set-Content (Join-Path $dir 'blockstats.json')
} finally {if ($client) {$client.Dispose()}; if (!$process.HasExited) {Stop-Process -Id $process.Id -Force}; $process.WaitForExit()}
if ((Get-FileHash -LiteralPath $patriot).Hash -ne $before[0] -or (Get-FileHash -LiteralPath $toshiba).Hash -ne $before[1]) {throw 'Identity fixture hash changed'}
if ($DuplicateIdentity -and (Get-FileHash -LiteralPath $duplicate).Hash -ne $duplicateHash) {throw 'Duplicate fixture changed'}
Write-Host 'PASS: post-report keyboard PageUp/PageDown/End and ignored character input; diagnostic raw UEFI boot; real identity passes; exact PCI/topology predicates verified; Toshiba excluded; no writable/authorization/confirmation symbols; zero write/flush; unchanged fixture SHA256.'
