param([ValidateSet('Info','Debug')][string]$ExpectedLogLevel='Info')
. "$PSScriptRoot/../scripts/Common.ps1"
$serial="$script:Build/phase6b4-depth-rejected-serial.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial -Force }
$process=Start-Process -FilePath (Get-Qemu) -ArgumentList @('-machine q35,i8042=off','-accel tcg','-m 128M','-smp 1',
    ('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d','-display none',
    ('-serial "file:{0}"' -f $serial),'-no-reboot','-no-shutdown',
    '-device qemu-xhci,id=xhci,msi=on,msix=on',
    '-device usb-hub,id=hub1,bus=xhci.0,port=1,ports=4',
    '-device usb-hub,id=hub2,bus=xhci.0,port=1.1,ports=4',
    '-device usb-hub,id=hub3,bus=xhci.0,port=1.1.1,ports=4',
    '-device usb-kbd,bus=xhci.0,port=1.1.1.1') -WindowStyle Hidden -PassThru
try {
    $until=[DateTime]::UtcNow.AddSeconds(30)
    do {
        Start-Sleep -Milliseconds 100
        $text=if (Test-Path $serial) {[string](Get-Content -LiteralPath $serial -Raw)} else {''}
        $text=[string]$text
        if ($text -match 'PANIC|Unhandled kernel exception') { throw $text }
    } while (!$text.Contains('$ ') -and [DateTime]::UtcNow -lt $until)
    if (!$text.Contains('$ ') -or $text -notmatch 'USB: device rejected(?:, VID 0x[0-9a-f]{4})?: ' -or
        [regex]::Matches($text,'(?m)^USB: device rejected').Count -ne 1 -or $text.Contains('USB_ENUM_REJECT_') -or
        $text.Contains('HID boot keyboard configured') -or
        [regex]::Matches($text,'USB2 hub configured, bounded port polling').Count -ne 2 -or
        ($ExpectedLogLevel -eq 'Debug' -and $text -notmatch 'USB resident DMA pages: 0x0*34\b')) { throw 'Excessive topology did not fail closed.' }
    New-Item -ItemType Directory -Force "$script:Build/verification/phase6b4" | Out-Null
    Copy-Item -LiteralPath $serial -Destination "$script:Build/verification/phase6b4/depth-rejected-serial.log" -Force
    Write-Host 'PASS: excessive third hub rejected, child never addressed, shell remains available; PS/2 absent.'
} finally {
    if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
    $process.Dispose()
}
