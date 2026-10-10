param([ValidateSet('Normal','Full')][string]$Mode = 'Normal')
. "$PSScriptRoot/../scripts/Common.ps1"

if ($Mode -eq 'Full') {
    & "$PSScriptRoot/Phase7D.ps1"
    if (!$?) { throw 'Full Phase 0-7D regression failed.' }
    Write-Host 'PASS: full Phase 0-7D regression mode.'
    return
}

& "$PSScriptRoot/../scripts/Build.ps1"
& "$PSScriptRoot/Inspect-Elf.ps1"
& "$PSScriptRoot/Inspect-Initramfs.ps1"
& "$PSScriptRoot/../scripts/New-Image.ps1"
& "$PSScriptRoot/Smoke.ps1" -Production
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
& "$PSScriptRoot/Inspect-UsbImage.ps1"
& "$PSScriptRoot/Smoke.ps1" -UsbDisk -Production
Write-Host 'PASS: normal regression mode (clean artifacts, BIOS CD and UEFI USB boot).'
