param(
    [switch]$UpdateImage,
    [switch]$Clean,
    [switch]$Verify
)
. "$PSScriptRoot/Common.ps1"

$selected=@($UpdateImage.IsPresent,$Clean.IsPresent,$Verify.IsPresent | Where-Object { $_ }).Count
if ($selected -gt 1) { throw 'Choose only one of -UpdateImage, -Clean, or -Verify.' }

if ($Clean) {
    & "$PSScriptRoot/Clean.ps1"
    return
}

if ($Verify) {
    $null=Get-Qemu
    $null=Get-UefiFirmware
}

# Build.ps1 owns compilation; image scripts validate and publish boot artifacts.
& "$PSScriptRoot/Build.ps1" -Regression:$Verify
if ($LASTEXITCODE -ne 0) { throw 'Build.ps1 failed; no image was published.' }
& "$PSScriptRoot/New-Image.ps1"
if ($LASTEXITCODE -ne 0) { throw 'New-Image.ps1 failed; the previous ISO remains published.' }
& "$PSScriptRoot/New-UsbImage.ps1" -OutputName 'seyrix-dev.img'
if ($LASTEXITCODE -ne 0) { throw 'Development image generation failed; the previous development image remains published.' }
[GC]::Collect(2,[GCCollectionMode]::Forced,$true,$true)

if ($Verify) {
    & "$script:Root/tests/Smoke.ps1"
    if ($LASTEXITCODE -ne 0) { throw 'BIOS/QEMU regression boot failed.' }
    & "$script:Root/tests/UsbBoot.ps1" -Image (Join-Path $script:Build 'seyrix-dev.img') -Regression
    if ($LASTEXITCODE -ne 0) { throw 'UEFI/QEMU development image boot failed.' }
}

$mode=if ($UpdateImage) {'rebuilt'} else {'built'}
Write-Host "Seyrix artifacts $mode and validated: build/seyrix.iso and build/seyrix-dev.img."
Write-Host 'The development image is rebuilt transactionally; file-level incremental updates are unsupported by the current ESP-only format.'
