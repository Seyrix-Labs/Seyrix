param([ValidateSet('seyrix-usb.img','seyrix-dev.img')][string]$OutputName='seyrix-usb.img')
. "$PSScriptRoot/Common.ps1"
. "$PSScriptRoot/UsbImage.ps1"
$inputFiles = Get-UsbImageInputs
$imagePath = Join-Path $script:Build $OutputName
$temporaryPath=$imagePath+'.tmp'
$backupPath=$imagePath+'.previous'
$manifestPath=$imagePath+'.manifest.json'
$temporaryManifestPath=$manifestPath+'.tmp'
$backupManifestPath=$manifestPath+'.previous'
# The output path is fixed inside the workspace. Reject link redirection;
# never accept device paths, disk numbers or an arbitrary destination.
foreach ($path in @($script:Root, $script:Build, $imagePath,$manifestPath)) {
    if (Test-Path -LiteralPath $path) {
        if ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "USB image path must not be a link: $path" }
    }
}
foreach ($path in @($temporaryPath,$backupPath,$manifestPath,$temporaryManifestPath,$backupManifestPath)) {
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Refusing linked image transaction path: $path" }
}
if ((Test-Path -LiteralPath $temporaryPath) -or (Test-Path -LiteralPath $backupPath) -or
    (Test-Path -LiteralPath $temporaryManifestPath) -or (Test-Path -LiteralPath $backupManifestPath)) {
    throw 'An image transaction artifact already exists. Preserve and inspect it before retrying.'
}
$isDevImage=$OutputName -ceq 'seyrix-dev.img'
if ($isDevImage -and (Test-Path -LiteralPath $imagePath)) {
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw 'Existing dev image has no ownership manifest; refusing to replace it.' }
    $manifest=Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    $existingHash=(Get-FileHash -LiteralPath $imagePath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($manifest.schema -ne 1 -or $manifest.image_sha256 -cne $existingHash) { throw 'Existing dev image differs from its manifest; refusing to replace possible user data.' }
} elseif ($isDevImage -and (Test-Path -LiteralPath $manifestPath)) {
    throw 'A dev-image manifest exists without its image; preserve and inspect the orphan manifest before rebuilding.'
}
$image = [SeyrixUsbImage]::Create($inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs)
[IO.File]::WriteAllBytes($temporaryPath, $image)
$image = $null
[SeyrixUsbImage]::Validate([IO.File]::ReadAllBytes($temporaryPath), $inputFiles.Efi, $inputFiles.Kernel, $inputFiles.Config, $inputFiles.Initramfs)
$newHash=(Get-FileHash -LiteralPath $temporaryPath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($isDevImage) {
    [ordered]@{schema=1;image_sha256=$newHash;layout='GPT with one FAT32 EFI System Partition';persistent_data=$false;updated_utc=[DateTimeOffset]::UtcNow.ToString('o')} |
        ConvertTo-Json | Set-Content -LiteralPath $temporaryManifestPath -Encoding ascii
}
$publishedImage=$false
try {
    if (Test-Path -LiteralPath $imagePath) {
        if ((Get-Item -LiteralPath $imagePath -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked image output: $imagePath" }
        [IO.File]::Replace($temporaryPath,$imagePath,$backupPath,$true)
    } else { [IO.File]::Move($temporaryPath,$imagePath) }
    $publishedImage=$true
    if ($isDevImage) {
        if (Test-Path -LiteralPath $manifestPath) { [IO.File]::Replace($temporaryManifestPath,$manifestPath,$backupManifestPath,$true) }
        else { [IO.File]::Move($temporaryManifestPath,$manifestPath) }
    }
} catch {
    if ($publishedImage -and (Test-Path -LiteralPath $backupPath)) {
        $failedImage=$imagePath+'.failed'
        if (Test-Path -LiteralPath $failedImage) { throw 'Publication rollback is blocked by an existing .failed artifact.' }
        [IO.File]::Replace($backupPath,$imagePath,$failedImage,$true)
    } elseif ($publishedImage -and !(Test-Path -LiteralPath $backupPath)) {
        Remove-Item -LiteralPath $imagePath -Force
    }
    throw
}
if (Test-Path -LiteralPath $backupPath) { Remove-Item -LiteralPath $backupPath -Force }
if (Test-Path -LiteralPath $backupManifestPath) { Remove-Item -LiteralPath $backupManifestPath -Force }
Write-Host "Created and validated $imagePath (128 MiB, GPT, FAT32 ESP, x64 UEFI removable-media loader)."
