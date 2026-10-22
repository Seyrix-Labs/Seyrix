param([switch]$RuntimeOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
if (!$RuntimeOnly) {
    & "$PSScriptRoot/Phase6B.ps1"
    if (!$?) { throw 'Phase0-6B.1 regressions failed.' }
}
& "$PSScriptRoot/Pci.ps1"
$directory="$script:Build/verification/phase6b2"
New-Item -ItemType Directory -Force $directory | Out-Null
foreach ($legacy in @($false,$true)) {
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase6B2 -PciLegacy:$legacy
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        foreach ($ram in @(64,128,256)) {
            $tag=$(if ($legacy) {'legacy'} else {'ecam'})+'-'+$(if ($uefi) {'uefi'} else {'bios'})+"-$ram"
            $serial="$directory/$tag-serial.log"
            foreach ($artifact in @($serial,"$directory/$tag-unsupported.json","$directory/$tag-results.json")) {
                if (Test-Path -LiteralPath $artifact) { Remove-Item -LiteralPath $artifact -Force }
            }
            $arguments=@('-machine q35','-accel tcg',"-m ${ram}M",'-smp 1','-display none',
                ('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',
                ('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d',
                '-device pcie-pci-bridge,id=pcibridge,bus=pcie.0,addr=04.0',
                '-device qemu-xhci,id=pci0,bus=pcibridge,msi=on,msix=on,multifunction=on,addr=05.0',
                '-device qemu-xhci,id=pci1,bus=pcibridge,msi=on,msix=on,addr=05.1')
            if ($uefi) {
                $firmware=Get-UefiFirmware
                Copy-Item -LiteralPath $firmware.Vars -Destination "$directory/$tag-vars.fd" -Force
                $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"',
                    '-drive if=pflash,format=raw,file="'+"$directory/$tag-vars.fd"+'"')
            }
            $qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardError "$directory/$tag-qemu.log"
            try {
                $until=[DateTime]::UtcNow.AddSeconds(45)
                do {
                    $text=''; if (Test-Path -LiteralPath $serial) { $text=[string](Get-Content -LiteralPath $serial -Raw) }
                    $text=$text -replace '\x1b\[[0-9;=]*[A-Za-z]',''
                    $classificationText=$text -replace '\x1b\[[0-9;=]*$',''
                    if ($uefi -and $ram -eq 64 -and ($classificationText -like '*PANIC: High memory allocator: Out of memory*') -and ($classificationText -notlike '*Seyrix Kernel*')) {
                        @{status='UNSUPPORTED';layer='Limine';ramMiB=64} | ConvertTo-Json | Set-Content "$directory/$tag-unsupported.json"
                        Write-Host "UNSUPPORTED: $tag pre-kernel Limine failure; not a Seyrix pass."; break
                    }
                    # Firmware serial output can end mid-message. Wait only for
                    # a prefix of the known pre-kernel failure, within this boot's
                    # deadline; never classify a partial panic as unsupported.
                    if ($uefi -and $ram -eq 64 -and $classificationText -notlike '*Seyrix Kernel*' -and
                        $classificationText -match '(PANIC:[^\r\n]*)$' -and
                        'PANIC: High memory allocator: Out of memory'.StartsWith($Matches[1].TrimEnd()) -and
                        !$qemu.HasExited -and [DateTime]::UtcNow -lt $until) {
                        Start-Sleep -Milliseconds 100
                        continue
                    }
                    if ($classificationText -match 'PANIC|SEYRIX EXCEPTION') { throw $classificationText }
                    if (($text -like '*PASS: Phase6B2 complete runtime tests.*')) {
                        $values=@{status='PASS';backend=$(if ($legacy) {'legacy'} else {'ecam'});firmware=$(if ($uefi) {'UEFI'} else {'BIOS'});ramMiB=$ram}
                        foreach ($label in @('PMM baseline','PMM final','architecture page-table frames','config pages','bridges','released IRQ handles','quarantined vectors final','live BAR pages final')) {
                            if ($text -match ('Phase6B2 '+[regex]::Escape($label)+': 0x([0-9a-f]+)')) { $values[$label]=[Convert]::ToUInt64($Matches[1],16) }
                        }
                        $values | ConvertTo-Json | Set-Content "$directory/$tag-results.json"
                        Write-Host "PASS: $tag generic PCI runtime."; break
                    }
                    if ($qemu.HasExited -or [DateTime]::UtcNow -gt $until) { throw "Phase6B2 timeout: $tag" }
                    Start-Sleep -Milliseconds 100
                } while ($true)
            } finally { if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force; $qemu.WaitForExit() } }
        }
    }
    & "$PSScriptRoot/../scripts/Build.ps1" -PciLegacy:$legacy -PciIrqDeliveryTest
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -DualController
    $backendTag=if ($legacy) {'legacy'} else {'ecam'}
    $dualSerial="$script:Build/phase6a-usb-128-Both-dual-serial.log"
    $dualText=Get-Content -LiteralPath $dualSerial -Raw
    $isrs=@([regex]::Matches($dualText,'Phase6A xHCI ISR calls: 0x([0-9a-f]+)') | ForEach-Object {[Convert]::ToUInt64($_.Groups[1].Value,16)})
    if ($isrs.Count -ne 2 -or !$isrs[0] -or !$isrs[1] -or [regex]::Matches($dualText,'PASS: PCI IRQ hardware command completion.').Count -ne 2) { throw 'Both PCI owners must prove actual hardware completion dispatch.' }
    Copy-Item -LiteralPath $dualSerial -Destination "$directory/$backendTag-dual-usb-serial.log" -Force
    & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode MSI
    Copy-Item -LiteralPath "$script:Build/phase6a-usb-128-MSI-serial.log" -Destination "$directory/$backendTag-msi-usb-serial.log" -Force
    & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode INTx
    Copy-Item -LiteralPath "$script:Build/phase6a-usb-128-serial.log" -Destination "$directory/$backendTag-intx-usb-serial.log" -Force
}
} finally {
& "$PSScriptRoot/../scripts/Build.ps1"
& "$PSScriptRoot/Inspect-Elf.ps1"
& "$PSScriptRoot/Inspect-Initramfs.ps1"
& "$PSScriptRoot/../scripts/New-Image.ps1"
}
Write-Host 'PASS: Phase6B2 selected test scope. Modern PCI INTx routing remains Phase6B.3.'








