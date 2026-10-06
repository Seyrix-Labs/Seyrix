param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    & "$PSScriptRoot/Phase6A.ps1" -SkipClean:$SkipClean
    if (!$?) { throw 'Phase0-6A regression chain failed.' }
    & "$PSScriptRoot/Phase6B1.ps1"
    & "$PSScriptRoot/Phase6B1.ps1" -SkipBuild -Firmware BIOS -MemoryMiB 128 -NoSerial
    & "$PSScriptRoot/Phase6B1.ps1" -SkipBuild -Firmware BIOS -MemoryMiB 128 -NoVga
    Write-Host 'PASS: Phase6B1 supported firmware targets and full Phase0-6A chain; UEFI 64 MiB is a recorded pre-kernel bootloader limitation. Full Phase6B remains INCOMPLETE.'
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}
