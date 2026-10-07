param([ValidateSet('missing','malformed','unsupported','conflict','bad-length')][string]$Case, [switch]$Uefi)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/phase6b3"
New-Item -ItemType Directory -Force $directory | Out-Null
$tag="$Case-"+$(if ($Uefi) {'uefi'} else {'bios'})
$serial="$directory/$tag-serial.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial -Force }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$arguments=@('-machine q35','-accel tcg','-m 128M','-smp 1','-display none','-no-reboot','-no-shutdown',
    '-device qemu-xhci,id=xhci,msi=off,msix=off','-device usb-kbd,bus=xhci.0',
    ('-serial "file:{0}"' -f $serial),('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d',
    '-S',"-gdb tcp:127.0.0.1:$port")
if ($Uefi) {
    $firmware=Get-UefiFirmware
    Copy-Item -LiteralPath $firmware.Vars -Destination "$directory/$tag-vars.fd" -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"',
        '-drive if=pflash,format=raw,file="'+"$directory/$tag-vars.fd"+'"')
}
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardError "$directory/$tag-qemu.log"
try {
    $python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
    Invoke-Tool $python @("$PSScriptRoot/qemu_routing_inject.py",[string]$port,"$script:Build/seyrix-kernel.elf","$directory/fixtures/$Case.aml","$directory/$tag-injection.json")
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    do {
        $text=''; if (Test-Path -LiteralPath $serial) { $text=[string](Get-Content -LiteralPath $serial -Raw) }
        if ($text -match 'SEYRIX PANIC|SEYRIX EXCEPTION') { throw $text }
        if ($text.Contains('$ ')) { break }
        if ($qemu.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw "Negative routing timeout: $Case" }
        Start-Sleep -Milliseconds 100
    } while ($true)
    if (!$text.Contains('USB: initialization failed') -or $text.Contains('PCI INTx IOAPIC routed') -or $text.Contains('USB IRQ: using INTx')) { throw 'Invalid firmware route was not rejected.' }
    if ($Case -ne 'missing' -and !$text.Contains('ACPI PCI routing: unsupported or absent; INTx rejected')) { throw 'Bad namespace was published.' }
    if ($text -notmatch 'USB resident DMA pages: 0x0+\b') { throw 'Failed INTx setup did not roll back DMA.' }
    $pmm=@{}
    foreach ($label in @('before','after')) {
        if ($text -notmatch "Phase6A PMM $label USB: 0x([0-9a-f]+)") { throw 'Missing setup PMM accounting.' }
        $pmm[$label]=[Convert]::ToUInt64($Matches[1],16)
    }
    if ($text -notmatch 'USB resident MMIO page-table pages: 0x([0-9a-f]+)' -or $pmm['before']-$pmm['after'] -ne [Convert]::ToUInt64($Matches[1],16)) { throw 'Failed firmware routing leaked PMM frames.' }
    @{status='PASS';case=$Case;firmware=$(if ($Uefi) {'UEFI'} else {'BIOS'});result='real xHCI setup rejected firmware route; PS2 shell available'} | ConvertTo-Json | Set-Content "$directory/$tag-results.json"
    Write-Host "PASS: QEMU $tag firmware rejection with PS2 shell preserved."
} finally {
    if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force; $qemu.WaitForExit() }
    $qemu.Dispose()
}
