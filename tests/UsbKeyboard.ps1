param([switch]$DualController, [switch]$IntxShared, [ValidateRange(0,2)][int]$BridgeDepth=0, [string]$RoutingFixture='', [switch]$PollExpected, [ValidateSet('INTx','MSI','MSIX','Both')][string]$IrqMode='INTx', [int]$MemoryMiB=128, [switch]$Uefi, [switch]$Trace, [switch]$UsbDisk, [switch]$Mouse,
    [ValidateSet(1,2)][int]$UsbVersion=2, [ValidateRange(0,2)][int]$HubDepth=0, [switch]$TwoKeyboards, [switch]$KeyboardOnSecond, [switch]$Hotplug, [switch]$ConnectAfterBoot, [switch]$HubHotplug,
    [ValidatePattern('^[a-z0-9-]*$')][string]$EvidenceSuffix='',
    [ValidateSet('Info','Debug','Trace')][string]$ExpectedLogLevel='Info')
. "$PSScriptRoot/../scripts/Common.ps1"
$tag=[string]$MemoryMiB
if ($IrqMode -ne 'INTx') { $tag+='-'+$IrqMode }
if ($DualController) { $tag+='-dual' }
if ($IntxShared) { $tag+='-shared' }
if ($BridgeDepth) { $tag+="-bridge$BridgeDepth" }
if ($RoutingFixture) { $tag+='-fixture' }
if ($PollExpected) { $tag+='-poll' }
if ($Uefi) { $tag+='-uefi' }
if ($UsbDisk) { $tag+='-usbdisk' }
if ($Mouse) { $tag+='-mouse' }
if ($ExpectedLogLevel -ne 'Info') { $tag+="-log-$($ExpectedLogLevel.ToLowerInvariant())" }
if ($UsbVersion -eq 1) { $tag+='-fullspeed' }
if ($HubDepth) { $tag+="-hub$HubDepth" }
if ($TwoKeyboards) { $tag+='-two' }
if ($KeyboardOnSecond) { $tag+='-second' }
if ($Hotplug) { $tag+='-hotplug' }
if ($ConnectAfterBoot) { $tag+='-afterboot' }
if ($HubHotplug) { $tag+='-hubhotplug' }
if ($EvidenceSuffix) { $tag+="-$EvidenceSuffix" }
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
$topology=@(); $extraDevices=@(); $location=''
if ($BridgeDepth) {
    $topology+= '-device pcie-pci-bridge,id=routebridge,bus=pcie.0,addr=04.0'
    $location=',bus=routebridge,addr=05.0'
    if ($BridgeDepth -eq 2) {
        $topology+='-device pci-bridge,id=nestedbridge,bus=routebridge,addr=03.0,chassis_nr=2'
        $location=',bus=nestedbridge,addr=05.0'
    }
}
if ($IntxShared) {
    if ($IrqMode -ne 'INTx' -or $BridgeDepth -or $DualController) { throw 'IntxShared requires INTx, root bus, and no DualController flag.' }
    $location=',bus=pcie.0,addr=03.0,multifunction=on'
    $extraDevices+='-device qemu-xhci,id=xhci2,bus=pcie.0,addr=03.1,msi=off,msix=off'
}
if ($RoutingFixture) {
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    $listener.Start(); $gdbPort=$listener.LocalEndpoint.Port; $listener.Stop()
    $topology+=@('-S',"-gdb tcp:127.0.0.1:$gdbPort")
}
$usbBus=if ($KeyboardOnSecond) {'xhci2.0'} else {'xhci.0'}
if ($KeyboardOnSecond -and !$DualController) { throw 'KeyboardOnSecond requires DualController.' }
if ($DualController) { $extraDevices+='-device qemu-xhci,id=xhci2,msi=on,msix=on' }
$usbPath='1'
for ($tier=1;$tier -le $HubDepth;++$tier) {
    $extraDevices+="-device usb-hub,id=hub$tier,bus=$usbBus,port=$usbPath,ports=4"
    $usbPath+='.1'
}
$keyboardDevice="-device usb-kbd,id=usbkeys,bus=$usbBus,port=$usbPath,usb_version=$UsbVersion"
if (!$ConnectAfterBoot) { $extraDevices+=$keyboardDevice }
if ($Mouse -and $TwoKeyboards) { throw 'Mouse output check uses root port 2, already assigned to the second keyboard.' }
if ($Mouse) { $extraDevices+='-device usb-mouse,id=usbmouse,bus=xhci.0,port=2' }
if ($TwoKeyboards) { $extraDevices+="-device usb-kbd,id=usbkeys2,bus=$usbBus,port=2,usb_version=$UsbVersion" }
$arguments=$topology+@('-machine q35,i8042=off','-accel tcg',"-m ${MemoryMiB}M",'-smp 1',
    '-display none',
    ('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',
    ('-device qemu-xhci,id=xhci,msi='+$(if ($IrqMode -in @('MSI','Both')) {'on'} else {'off'})+',msix='+$(if ($IrqMode -in @('MSIX','Both')) {'on'} else {'off'})+$location),
    "-qmp tcp:127.0.0.1:${port},server=on,wait=off")+$boot+$extraDevices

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
    if ($RoutingFixture) {
        $python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
        Invoke-Tool $python @("$PSScriptRoot/qemu_routing_inject.py",[string]$gdbPort,"$script:Build/seyrix-kernel.elf",[IO.Path]::GetFullPath($RoutingFixture),"$script:Build/phase6b3-$tag-injection.json")
    }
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
    if ($ConnectAfterBoot) {
        AwaitText '$ '
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-kbd';id='usbkeys';bus=$usbBus;port=$usbPath;usb_version=$UsbVersion}}
    }
    AwaitText 'USB PHASE: HID boot keyboard configured, interrupt IN armed.'
    AwaitText '$ '
    if ($Mouse -and $ExpectedLogLevel -eq 'Trace') {
        $null=Qmp @{execute='input-send-event';arguments=@{events=@(
            @{type='rel';data=@{axis='x';value=40}},@{type='rel';data=@{axis='y';value=20}})}}
        Start-Sleep -Milliseconds 100
        $null=Qmp @{execute='input-send-event';arguments=@{events=@(@{type='btn';data=@{button='left';down=$true}})}}
        Start-Sleep -Milliseconds 100
        $null=Qmp @{execute='input-send-event';arguments=@{events=@(@{type='btn';data=@{button='left';down=$false}})}}
    }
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
    function AwaitCount($marker,$count) {
        $until=[DateTime]::UtcNow.AddSeconds(10)
        do {
            Start-Sleep -Milliseconds 100
            $s=[string](Get-Content -LiteralPath $serial -Raw)
            if ([regex]::Matches($s,[regex]::Escape($marker)).Count -ge $count) { return }
        } while ([DateTime]::UtcNow -lt $until)
        throw "Missing $count occurrences of $marker"
    }
    if ($TwoKeyboards) {
        AwaitCount 'HID boot keyboard configured, interrupt IN armed' 2
        $null=Qmp @{execute='device_del';arguments=@{id='usbkeys2'}}
        AwaitCount 'device detached, slot and DMA retired' 1
        TypeCommand 'echo first keyboard'; AwaitText "first keyboard`r`n"
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-kbd';id='usbkeys2';bus=$usbBus;port='2';usb_version=$UsbVersion}}
        AwaitCount 'HID boot keyboard configured, interrupt IN armed' 3
        $null=Qmp @{execute='device_del';arguments=@{id='usbkeys'}}
        AwaitCount 'device detached, slot and DMA retired' 2
        TypeCommand 'echo second keyboard'; AwaitText "second keyboard`r`n"
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-kbd';id='usbkeys';bus=$usbBus;port=$usbPath;usb_version=$UsbVersion}}
        AwaitCount 'HID boot keyboard configured, interrupt IN armed' 4
    }
    if ($Hotplug -and $TwoKeyboards) { throw 'Use independent TwoKeyboards and Hotplug test runs.' }
    if ($Hotplug) {
        for ($cycle=0;$cycle -lt 3;++$cycle) {
            $null=Qmp @{execute='device_del';arguments=@{id='usbkeys'}}
            $until=[DateTime]::UtcNow.AddSeconds(10)
            do {
                Start-Sleep -Milliseconds 100
                $s=[string](Get-Content -LiteralPath $serial -Raw)
            } while ([regex]::Matches($s,'device detached, slot and DMA retired').Count -lt ($cycle+1) -and [DateTime]::UtcNow -lt $until)
            if ([regex]::Matches($s,'device detached, slot and DMA retired').Count -lt ($cycle+1)) { throw 'USB detach was not retired.' }
            $null=Qmp @{execute='device_add';arguments=@{driver='usb-kbd';id='usbkeys';bus=$usbBus;port=$usbPath;usb_version=$UsbVersion}}
            $until=[DateTime]::UtcNow.AddSeconds(10)
            do {
                Start-Sleep -Milliseconds 100
                $s=[string](Get-Content -LiteralPath $serial -Raw)
            } while ([regex]::Matches($s,'HID boot keyboard configured, interrupt IN armed').Count -lt ($cycle+2+[int]$TwoKeyboards.IsPresent) -and [DateTime]::UtcNow -lt $until)
            if ([regex]::Matches($s,'HID boot keyboard configured, interrupt IN armed').Count -lt ($cycle+2+[int]$TwoKeyboards.IsPresent)) { throw 'USB replug did not configure.' }
        }
        $s=[string](Get-Content -LiteralPath $serial -Raw)
        $expectedConnections=4+$HubDepth # Initial hub chain plus keyboard and three keyboard replug cycles.
        if ([regex]::Matches($s,'USB: device connected; enumeration started\.').Count -ne $expectedConnections -or
            [regex]::Matches($s,'USB: device removal or retirement detected\.').Count -ne 3) {
            throw 'USB hotplug did not report one connection and removal message per device transition.'
        }
        TypeCommand 'echo replug works'; AwaitText "replug works`r`n"
    }
    if ($HubHotplug) {
        if (!$HubDepth) { throw 'HubHotplug requires a hub topology.' }
        $s=[string](Get-Content -LiteralPath $serial -Raw)
        $beforeDetach=[regex]::Matches($s,'device detached, slot and DMA retired').Count
        $beforeKeyboard=[regex]::Matches($s,'HID boot keyboard configured, interrupt IN armed').Count
        $beforeHubs=[regex]::Matches($s,'USB2 hub configured, bounded port polling').Count
        $null=Qmp @{execute='device_del';arguments=@{id='hub1'}}
        AwaitCount 'device detached, slot and DMA retired' ($beforeDetach+$HubDepth+1)
        # QEMU releases downstream ports when the hub disappears. Retire any
        # remaining detached QOM objects before recreating the physical tree.
        $ids=@('usbkeys')+$(if ($HubDepth -eq 2) {@('hub2')} else {@()})
        foreach ($id in $ids) {
            $objects=Qmp @{execute='qom-list';arguments=@{path='/machine/peripheral'}}
            if (@($objects.return | Where-Object {$_.name -eq $id}).Count) { $null=Qmp @{execute='device_del';arguments=@{id=$id}} }
        }
        $until=[DateTime]::UtcNow.AddSeconds(10)
        do {
            $objects=Qmp @{execute='qom-list';arguments=@{path='/machine/peripheral'}}
            $remaining=@($objects.return | Where-Object {$_.name -in ($ids+@('hub1'))}).Count
            if (!$remaining) { break }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        if ($remaining) { throw 'QEMU hub tree object deletion did not finish.' }
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-hub';id='hub1';bus=$usbBus;port='1';ports=4}}
        if ($HubDepth -eq 2) { $null=Qmp @{execute='device_add';arguments=@{driver='usb-hub';id='hub2';bus=$usbBus;port='1.1';ports=4}} }
        $null=Qmp @{execute='device_add';arguments=@{driver='usb-kbd';id='usbkeys';bus=$usbBus;port=$usbPath;usb_version=$UsbVersion}}
        AwaitCount 'USB2 hub configured, bounded port polling' ($beforeHubs+$HubDepth)
        AwaitCount 'HID boot keyboard configured, interrupt IN armed' ($beforeKeyboard+1)
        TypeCommand 'echo hub replug works'; AwaitText "hub replug works`r`n"
    }
    TypeCommand 'help'; AwaitText 'help clear echo pwd ls cat info stat checksum mount umount exit; hello filetest'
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
        'controller running','device connected; enumeration started','HID boot keyboard configured',
        'keyboard input received through IRQ and generic queue')) {
        if (!$s.Contains($marker)) { throw "Missing USB milestone $marker" }
    }
    if ($Mouse) {
        if (!$Hotplug -and !$HubHotplug -and
            [regex]::Matches($s,'USB PHASE: HID boot keyboard configured, interrupt IN armed\.').Count -ne 1) {
            throw 'The single USB keyboard did not produce exactly one successful initialization message.'
        }
        if ([regex]::Matches($s,'USB PHASE: HID boot mouse configured, interrupt IN armed\.').Count -ne 1) {
            throw 'The attached USB mouse did not produce exactly one successful initialization message.'
        }
        if ($ExpectedLogLevel -eq 'Info') {
            foreach ($verboseMarker in @('USB DIAG: mouse','last boot prefix (buttons/X/Y)','report interval min ns','USB TRACE:')) {
                if ($s.Contains($verboseMarker)) { throw "Default INFO logging emitted verbose HID diagnostics: $verboseMarker" }
            }
        } elseif (!$s.Contains('USB DIAG: mouse') -or !$s.Contains('report interval min ns')) {
            throw "ExpectedLogLevel $ExpectedLogLevel did not enable bounded mouse diagnostics."
        }
        if ($ExpectedLogLevel -eq 'Trace' -and (!$s.Contains('USB TRACE: HID mouse dx=') -or
            !$s.Contains('USB TRACE: HID keyboard report:') -or !$s.Contains('USB TRACE: xHCI event type:'))) {
            throw 'TRACE logging did not emit xHCI events and keyboard/mouse reports.'
        }
        if ($ExpectedLogLevel -ne 'Trace' -and $s.Contains('USB TRACE:')) {
            throw "ExpectedLogLevel $ExpectedLogLevel emitted TRACE input or controller events."
        }
    }
    $route = @{INTx='USB IRQ: using INTx'; MSI='USB IRQ: using MSI vector'; MSIX='USB IRQ: using MSI-X vector'; Both='USB IRQ: using MSI-X vector'}
    if ($DualController) {
        $vectors=@([regex]::Matches($s,'USB IRQ: using MSI-X vector ([0-9A-F]{2})') | ForEach-Object { $_.Groups[1].Value })
        if ($vectors.Count -ne 2 -or $vectors[0] -eq $vectors[1]) { throw 'Two controllers did not get distinct MSI-X vectors.' }
    }
    if (!$s.Contains($route[$IrqMode])) { throw "Wrong interrupt route for $IrqMode" }
    if ($IrqMode -eq 'INTx' -and !$PollExpected) {
        if (!$s.Contains('PCI INTx IOAPIC routed')) { throw 'INTx must use firmware routing through IOAPIC.' }
        $totals=@([regex]::Matches($s,'Phase6B3 INTx total: 0x([0-9a-f]+)') | ForEach-Object {[Convert]::ToUInt64($_.Groups[1].Value,16)})
        $eois=@([regex]::Matches($s,'Phase6B3 INTx EOI: 0x([0-9a-f]+)') | ForEach-Object {[Convert]::ToUInt64($_.Groups[1].Value,16)})
        $claimed=@([regex]::Matches($s,'Phase6B3 INTx claimed: 0x([0-9a-f]+)') | ForEach-Object {[Convert]::ToUInt64($_.Groups[1].Value,16)})
        if (!$totals.Count -or $totals.Count -ne $eois.Count -or $totals.Count -ne $claimed.Count) { throw 'Missing IOAPIC accounting.' }
        for ($i=0;$i -lt $totals.Count;++$i) { if (!$totals[$i] -or $totals[$i] -ne $eois[$i] -or $totals[$i] -ne $claimed[$i]) { throw 'INTx delivery/claim/EOI mismatch.' } }
        if ($s -notmatch 'Phase6B3 INTx unclaimed: 0x0+\b' -or $s -notmatch 'Phase6B3 INTx storm masked: 0x0+\b') { throw 'INTx unclaimed storm.' }
        $expectedHandles=if ($IntxShared) {2} else {1}
        $expectedHandles += [regex]::Matches($s,'AHCI IRQ: ').Count
        if ($s -notmatch 'Phase6B3 PCI IRQ live handles: 0x([0-9a-f]+)' -or [Convert]::ToUInt64($Matches[1],16) -ne $expectedHandles -or $s -notmatch 'Phase6B3 PCI IRQ table pages: 0x0+\b') { throw 'Unexpected PCI IRQ resources.' }
        if ($IntxShared) {
            $vectors=@([regex]::Matches($s,'PCI INTx vector: 0x([0-9a-f]+)') | ForEach-Object {$_.Groups[1].Value})
            if ($vectors.Count -ne 2 -or $vectors[0] -ne $vectors[1] -or $s -notmatch 'Phase6B3 INTx handlers: 0x0*2\b' -or [regex]::Matches($s,'PASS: PCI IRQ hardware command completion.').Count -ne 2) { throw 'Two live PCI owners did not prove shared delivery.' }
        }
    }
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
    foreach ($name in @('xHCI ISR calls','polled events','USB IRQs','HID reports','USB errors')) {
        $counts[$name]=0L
        foreach ($m in [regex]::Matches($s,('Phase6A '+$name+': 0x([0-9a-f]+)'))) { $counts[$name] += [Convert]::ToInt64($m.Groups[1].Value,16) }
    }
    $dmaControllers=@([regex]::Matches($s,'Phase6A resident DMA pages: 0x([0-9a-f]+)'))
    if ($dmaControllers.Count -ne (1+[int]($DualController.IsPresent -or $IntxShared.IsPresent))) { throw 'Missing controller DMA accounting.' }
    foreach ($m in $dmaControllers) { if ([Convert]::ToInt64($m.Groups[1].Value,16) -ne 52) { throw 'Unexpected controller DMA pool.' } }
    if ($counts['USB IRQs'] -lt 100 -or $counts['HID reports'] -lt 500 -or $counts['USB errors']) { throw 'USB IRQ/report counts failed.' }
    if ($HubDepth -and [regex]::Matches($s,'USB2 hub configured, bounded port polling').Count -ne ($HubDepth*(1+[int]$HubHotplug.IsPresent))) { throw 'Missing supported hub objects.' }
    if ($HubDepth -eq 2 -and $ExpectedLogLevel -eq 'Debug' -and !$s.Contains('USB route string: 0x0000000000000011')) { throw 'Nested route did not retain both tiers.' }
    if ($s -notmatch 'Phase5C thread slots final: 0x0*4\b') { throw 'Unexpected resident kernel workers.' }
    $activeKeyboards=0; $activeHubs=0; $quarantined=0
    foreach ($m in [regex]::Matches($s,'Phase6B4 active USB keyboards: 0x([0-9a-f]+)')) { $activeKeyboards += [Convert]::ToInt32($m.Groups[1].Value,16) }
    foreach ($m in [regex]::Matches($s,'Phase6B4 active USB hubs: 0x([0-9a-f]+)')) { $activeHubs += [Convert]::ToInt32($m.Groups[1].Value,16) }
    foreach ($m in [regex]::Matches($s,'Phase6B4 quarantined USB devices: 0x([0-9a-f]+)')) { $quarantined += [Convert]::ToInt32($m.Groups[1].Value,16) }
    if ($activeKeyboards -ne (1+[int]$TwoKeyboards.IsPresent) -or $activeHubs -ne $HubDepth -or $quarantined) { throw 'USB object ownership did not recover.' }
    $residentTotal=0L
    foreach ($m in [regex]::Matches($s,'Phase6A resident (?:DMA pages|MMIO page-table pages|USB worker pages): 0x([0-9a-f]+)')) { $residentTotal += [Convert]::ToInt64($m.Groups[1].Value,16) }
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
