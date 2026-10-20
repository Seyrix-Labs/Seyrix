param([string]$Image='',[switch]$Regression,[switch]$Production)
if ($Regression -and $Production) { throw 'Select only one UEFI boot expectation.' }
. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/../scripts/Validate-Tools.ps1" -Stage Uefi
if (!$Image) { $Image=Join-Path $script:Build 'seyrix-usb.img' }
$imagePath=[IO.Path]::GetFullPath($Image)
$devImagePath=[IO.Path]::GetFullPath((Join-Path $script:Build 'seyrix-dev.img'))
if ($imagePath -ceq $devImagePath) {
    $manifestPath=$imagePath+'.manifest.json'
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw 'Development image verification manifest is missing.' }
    $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $imageHash=(Get-FileHash -LiteralPath $imagePath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($manifest.schema -ne 1 -or $manifest.image_sha256 -cne $imageHash -or
        $manifest.layout -cne 'GPT with one FAT32 EFI System Partition' -or $manifest.persistent_data) {
        throw 'Development image differs from its validated build manifest.'
    }
    Write-Host 'PASS: development image SHA-256 matches its manifest from the pre-publication GPT/FAT32 validation.'
    & "$PSScriptRoot/Inspect-UsbImage.ps1" -ImagePath $imagePath -NegativeControls
} else {
    & "$PSScriptRoot/Inspect-UsbImage.ps1" -ImagePath $imagePath -NegativeControls
}
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
$framebufferExpectation=if ($imagePath -ceq $devImagePath) {'Any'} else {'Displayed'}
& "$PSScriptRoot/Smoke.ps1" -UsbDisk -UsbDiskImage $Image -Production:$Production -Framebuffer $framebufferExpectation -TimeoutSeconds 120 `
    -Screenshot "$script:Build/verification/usb-uefi-framebuffer.ppm"
foreach ($kind in @('serial', 'registers', 'qemu', 'pic')) {
    Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$script:Build/verification/usb-uefi-$kind.log"
}
Copy-Item -LiteralPath "$script:Build/uefi-qemu-command.txt" -Destination "$script:Build/verification/usb-uefi-command.txt"
$framebufferResult=if ($framebufferExpectation -eq 'Displayed') {'framebuffer verified'} else {'framebuffer not asserted'}
$bootMode=if ($Production) {'production'} else {'regression'}
Write-Host "PASS: raw USB disk boot through EDK2 UEFI with fresh NVRAM, $framebufferResult and complete $bootMode Phase 0-4 serial/register checks; no CD-ROM attached."
