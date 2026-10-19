param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    & "$PSScriptRoot/Phase5C.ps1" -SkipClean:$SkipClean
    if (!$?) { throw 'Complete Phase0-5C regression chain failed.' }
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
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -Mouse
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
    & "$PSScriptRoot/../scripts/Build.ps1" -UsbPoll -LogLevel Debug
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/UsbKeyboard.ps1" -MemoryMiB 128 -IrqMode MSIX -PollExpected -ExpectedLogLevel Debug
    Write-Host 'PASS: Phase6A automated USB suite and complete Phase0-5C chain. Physical acceptance remains a separate measured test.'
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}
