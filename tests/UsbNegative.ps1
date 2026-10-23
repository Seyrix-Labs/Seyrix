param([ValidateSet('INTx','Both')][string]$IrqMode='INTx', [ValidateSet('Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout')][string[]]$Faults=@('Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout'))
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    foreach ($fault in $Faults) {
        & "$PSScriptRoot/../scripts/Build.ps1" -UsbFault $fault -LogLevel Debug
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        $serial="$script:Build/phase6a-negative-$fault.log"
        if ($IrqMode -ne 'INTx') { $serial="$script:Build/phase6a-negative-$fault-$IrqMode.log" }
        if (Test-Path $serial) { Remove-Item -LiteralPath $serial -Force }
        $process=Start-Process -FilePath (Get-Qemu) -ArgumentList @('-machine q35','-accel tcg','-m 128M','-smp 1',
            ('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d','-display none',
            ('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',
            ('-device qemu-xhci,id=xhci,msi='+$(if ($IrqMode -eq 'Both') {'on'} else {'off'})+',msix='+$(if ($IrqMode -eq 'Both') {'on'} else {'off'})),'-device usb-kbd,bus=xhci.0') -WindowStyle Hidden -PassThru
        try {
            $until=[DateTime]::UtcNow.AddSeconds(30); $text=''
            do {
                if (Test-Path $serial) { $text=[string](Get-Content -LiteralPath $serial -Raw) }
                if ($text -match 'PANIC|Unhandled kernel exception') { throw $text }
                if ($text -and $text.Contains('$ ')) { break }
                Start-Sleep -Milliseconds 100
            } while ([DateTime]::UtcNow -lt $until)
            if (!$text -or !$text.Contains('$ ')) { throw "USB $fault prevented shell startup." }
            $expected=@{Bar='malformed/unsupported MMIO BAR'; Reset='controller reset timeout';
                Cnr='controller-not-ready timeout'; Capability='unsupported capabilities/firmware handoff';
                CommandError='command/transfer failed or timed out'; CompletionTimeout='command/transfer failed or timed out'}
            if ($IrqMode -eq 'Both' -and $fault -in @('CommandError','CompletionTimeout') -and !$text.Contains('USB IRQ: using MSI-X vector')) { throw 'Negative case did not exercise MSI-X.' }
            if (!$text.Contains($expected[$fault])) { throw "Missing $fault rejection." }
            if ($text -notmatch 'USB resident DMA pages: 0x([0-9a-f]+)') { throw 'Missing DMA accounting.' }
            $dma=[Convert]::ToUInt64($Matches[1],16)
            $expectedDma=0; if ($fault -in @('CommandError','CompletionTimeout')) { $expectedDma=52 }
            if ($dma -ne $expectedDma) { throw "DMA rollback failed for $fault ($dma pages)." }
            if ($fault -eq 'CommandError' -and $text -notmatch 'USB completion code: 0x0*[1-9a-f][0-9a-f]*') { throw 'No actual controller command error received.' }
            if ($fault -eq 'CompletionTimeout') {
                $quarantineMatch=[regex]::Match($text,'USB_XHCI_QUARANTINE_RESULT (\{[^\r\n]+\})')
                if (!$quarantineMatch.Success) { throw 'Completion timeout did not emit structured xHCI quarantine evidence.' }
                $quarantine=$quarantineMatch.Groups[1].Value | ConvertFrom-Json
                if (!$quarantine.interrupts_masked -or !$quarantine.halt_requested -or !$quarantine.halt_confirmed -or !$quarantine.pci_bus_master_disabled -or !$quarantine.dma_resources_retained -or !$quarantine.controller_submissions_blocked -or !$quarantine.device_slots_invalidated) { throw 'Completion timeout did not prove interrupt masking, controller halt, bus-master disablement, DMA retention, and submission containment.' }
            }
            New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
            Copy-Item -LiteralPath $serial -Destination (Join-Path "$script:Build/verification" (Split-Path $serial -Leaf)) -Force
            Write-Host "PASS: USB $fault ($IrqMode) bounded rejection, DMA rollback/accounting, shell survives."
        } finally {
            if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
            $process.Dispose()
        }
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
