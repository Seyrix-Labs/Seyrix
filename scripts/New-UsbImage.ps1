. "$PSScriptRoot/Common.ps1"
. "$PSScriptRoot/UsbImage.ps1"
$inputFiles = Get-UsbImageInputs
$imagePath = Join-Path $script:Build 'seyrix-usb.img'
# The output path is fixed inside the workspace. Reject link redirection;
# never accept device paths, disk numbers or an arbitrary destination.
foreach ($path in @($script:Root, $script:Build, $imagePath)) {
    if (Test-Path -LiteralPath $path) {
        if ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "USB image path must not be a link: $path" }
    }
}
$image = [SeyrixUsbImage]::Create($inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs)
[IO.File]::WriteAllBytes($imagePath, $image)
$image = $null
# Reopen the actual artifact; validation never relies on staging directories.
[SeyrixUsbImage]::Validate([IO.File]::ReadAllBytes($imagePath), $inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs)
Write-Host "Created and validated $imagePath (128 MiB, GPT, FAT32 ESP, x64 UEFI removable-media loader)."
