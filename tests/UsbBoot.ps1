param([string]$Image='')
. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/../scripts/Validate-Tools.ps1" -Stage Uefi
if (!$Image) { $Image=Join-Path $script:Build 'seyrix-usb.img' }
& "$PSScriptRoot/Inspect-UsbImage.ps1" -Image $Image -NegativeControls
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
& "$PSScriptRoot/Smoke.ps1" -UsbDisk -UsbDiskImage $Image -Framebuffer Displayed -TimeoutSeconds 120 `
    -Screenshot "$script:Build/verification/usb-uefi-framebuffer.ppm"
foreach ($kind in @('serial', 'registers', 'qemu', 'pic')) {
    Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/usb-uefi-$kind.log"
}
Copy-Item -LiteralPath "$script:Build/uefi-qemu-command.txt" -Destination "$script:Build/verification/usb-uefi-command.txt"
Write-Host 'PASS: raw USB disk boot through EDK2 UEFI with fresh NVRAM, framebuffer and complete normal Phase 0-4 boot checks; no CD-ROM attached.'
