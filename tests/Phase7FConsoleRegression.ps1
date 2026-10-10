# Focused existing-fixture continuation after the TTY takeover fix.
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64,128,256)) { & "$PSScriptRoot/Interactive.ps1" -MemoryMiB $ram }
    & "$PSScriptRoot/Interactive.ps1" -MemoryMiB 128 -NoSerial
    foreach ($ram in @(64,128,256)) {
        $text=Get-Content -LiteralPath "$script:Build/phase5c-$ram-serial.log" -Raw
        if (!$text.Contains('USB: no xHCI controller; PS/2 remains available.')) { throw 'Missing explicit no-controller test result.' }
        if ($text -notmatch 'Phase6A PMM before USB: 0x([0-9a-f]+)') { throw 'Missing pre-USB PMM measurement.' }
        $before=[Convert]::ToUInt64($Matches[1],16)
        if ($text -notmatch 'Phase6A PMM after USB: 0x([0-9a-f]+)' -or $before -ne [Convert]::ToUInt64($Matches[1],16)) { throw 'No-controller USB initialization leaked PMM frames.' }
    }
    & "$PSScriptRoot/UsbNegative.ps1"
    if (!$?) { throw 'Phase6A negative suite failed.' }
    & "$PSScriptRoot/UsbNegative.ps1" -IrqMode Both -Faults CommandError,CompletionTimeout
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64,128,256)) { & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB $ram }
    foreach ($mode in @('MSI','MSIX','Both')) {
        & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -IrqMode $mode
        & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -IrqMode $mode -Uefi
    }
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -UsbVersion 1
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -Uefi
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
    & "$PSScriptRoot/Inspect-UsbImage.ps1" -NegativeControls
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -UsbDisk
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -IrqMode Both -DualController
    & "$PSScriptRoot/Interactive.ps1" -MemoryMiB 128 -XhciMsi
    & "$PSScriptRoot/../scripts/Build.ps1" -UsbPoll
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -IrqMode MSIX -PollExpected
    Write-Host 'PASS: existing Phase5C and Phase6A fixtures after TTY takeover fix. Prior Phase0-5B results are retained.'
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}

& "$PSScriptRoot/Phase6B1.ps1"
& "$PSScriptRoot/Phase6B1.ps1" -SkipBuild -Firmware BIOS -MemoryMiB 128 -NoSerial
& "$PSScriptRoot/Phase6B1.ps1" -SkipBuild -Firmware BIOS -MemoryMiB 128 -NoVga
@{status='PASS';scope='Phase5C, Phase6A, Phase6B1 existing fixtures after TTY takeover fix';prior='Phase0-5B completed before the failure; not repeated'} | ConvertTo-Json | Set-Content "$script:Build/verification/phase7f/console-recovery-results.json"
