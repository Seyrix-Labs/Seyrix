param(
    [string]$Target='',
    [Parameter(Mandatory=$true)][string]$Confirmation,
    [string]$Serial='', [string]$Wwn='', [string]$Controller='', [ValidateRange(-1,31)][int]$Port=-1
)
. "$PSScriptRoot/Common.ps1"
# Build.ps1 owns the explicit selection/confirmation and physical-mode guards.
& "$PSScriptRoot/Build.ps1" -BootCheckpoint 0 -PhysicalStorageWriteTest -PhysicalStorageWriteTarget $Target -PhysicalStorageWriteConfirmation $Confirmation -PhysicalStorageWriteSerial $Serial -PhysicalStorageWriteWwn $Wwn -PhysicalStorageWriteController $Controller -PhysicalStorageWritePort $Port
& "$PSScriptRoot/New-UsbImage.ps1"
$destination = Join-Path $script:Build 'physical-phase7d'
if (Test-Path -LiteralPath $destination) {
    if ((Get-Item -LiteralPath $destination).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Refusing linked artifact directory.' }
}
New-Item -ItemType Directory -Force -Path $destination | Out-Null
$image = Join-Path $destination 'seyrix-patriot-burst-write-acceptance-uefi.img'
foreach ($path in @($image, (Join-Path $destination 'manifest.json'))) {
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Refusing linked artifact file.' }
}
Copy-Item -LiteralPath (Join-Path $script:Build 'seyrix-usb.img') -Destination $image
$hash = (Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
[ordered]@{
    image = $image; sha256 = $hash; bytes = (Get-Item -LiteralPath $image).Length
    boot = 'x64 UEFI; normal startup; isolated physical acceptance mode'
    legacyDisplayName = $Target; backend = 'AHCI'; model = 'Patriot Burst'
    serial = $Serial; wwn = $Wwn; controller = $Controller; port = $Port
    identityPinned = [bool]($Serial -and $Wwn -and $Controller); automaticStart = $false
    runtimeConfirmationRequired = 'PATRIOT BURST DESTRUCTIVE WRITE TEST'
    sectors = 468862128; sectorBytes = 512; scratchFirst = 468861000; scratchLast = 468861031
    confirmation = $Confirmation; physicalHardwareResult = 'NOT RUN'
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
Write-Host "Physical acceptance image: $image"
Write-Host "SHA256: $hash"
