param([switch]$RuntimeOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/phase6b4"
New-Item -ItemType Directory -Force $directory | Out-Null
$result="$directory/results.json"
if (Test-Path -LiteralPath $result) { Remove-Item -LiteralPath $result -Force }
try {
    if (!$RuntimeOnly) {
        & "$PSScriptRoot/Phase6B3.ps1"
        if (!$?) { throw 'Phase0-6B.3 regression chain failed.' }
    }
    & "$PSScriptRoot/UsbTopology.ps1"
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 1 -Hotplug -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 2 -Hotplug -HubHotplug -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -TwoKeyboards -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -Hotplug -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -ConnectAfterBoot -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 1 -ConnectAfterBoot -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -DualController -KeyboardOnSecond -HubDepth 1 -Uefi:$uefi
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -UsbVersion 1 -HubDepth 2 -Uefi:$uefi
    }
    & "$PSScriptRoot/UsbTopologyRejected.ps1"
    @{status='PASS';scope=$(if ($RuntimeOnly) {'Phase6B4 focused tests'} else {'Phase0-6B4 full chain'});
        firmware=@('BIOS','UEFI');composite='production parser host fixture';tt='context construction, real high-speed hub scheduling requires hardware';
        deviceCapacity=8;hubDepth=2;hubPorts=8;mouse='deferred until desktop/windowing'} | ConvertTo-Json | Set-Content $result
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
Write-Host 'PASS: Phase6B4 selected scope, bounded hub keyboard routing, hotplug, multiple keyboard ownership and PMM accounting.'
