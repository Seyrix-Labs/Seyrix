param([switch]$SkipClean)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    & "$PSScriptRoot/Phase5B.ps1" -SkipClean:$SkipClean
    if (!$?) { throw 'Complete Phase0-5B regression chain failed.' }
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($ram in @(64,128,256)) { & "$PSScriptRoot/Interactive.ps1" -MemoryMiB $ram }
    & "$PSScriptRoot/Interactive.ps1" -MemoryMiB 128 -NoSerial
    Write-Host 'PASS: Phase5C plus complete Phase0-5B regression chain.'
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
