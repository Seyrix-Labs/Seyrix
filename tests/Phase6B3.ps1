param([switch]$RuntimeOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
try {
    if (!$RuntimeOnly) {
        & "$PSScriptRoot/Phase6B2.ps1"
        if (!$?) { throw 'Phase0-6B.2 regressions failed.' }
    }
    & "$PSScriptRoot/Acpi.ps1"
    & "$PSScriptRoot/Pci.ps1"
    & "$PSScriptRoot/Routing.ps1"
    & "$PSScriptRoot/SharedIntx.ps1"
    $directory="$script:Build/verification/phase6b3"
    New-Item -ItemType Directory -Force $directory | Out-Null
    $python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
    Invoke-Tool $python @("$PSScriptRoot/routing_qemu_fixtures.py")
    & "$PSScriptRoot/../scripts/Build.ps1" -PciIrqDeliveryTest
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    foreach ($uefi in @($false,$true)) {
        $firmwareTag=if ($uefi) {'uefi'} else {'bios'}
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode INTx -RoutingFixture "$directory/fixtures/direct.aml" -Uefi:$uefi
        $tag='128-fixture'+$(if ($uefi) {'-uefi'} else {''})
        $direct=Get-Content -LiteralPath "$script:Build/phase6a-usb-$tag-serial.log" -Raw
        if (!$direct.Contains('PCI INTx source: direct GSI') -or !$direct.Contains('PASS: PCI IRQ hardware command completion.')) { throw 'Direct-GSI hardware delivery missing.' }
        Copy-Item -LiteralPath "$script:Build/phase6a-usb-$tag-serial.log" -Destination "$directory/direct-$firmwareTag-serial.log" -Force
        Copy-Item -LiteralPath "$script:Build/phase6b3-$tag-injection.json" -Destination "$directory/direct-$firmwareTag-injection.json" -Force
        foreach ($depth in @(0,1,2)) {
            & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode INTx -BridgeDepth $depth -Uefi:$uefi
            $tag='128'+$(if ($depth) {"-bridge$depth"} else {''})+$(if ($uefi) {'-uefi'} else {''})
            $serial="$script:Build/phase6a-usb-$tag-serial.log"
            $text=Get-Content -LiteralPath $serial -Raw
            if (!$text.Contains('PASS: PCI IRQ hardware command completion.')) { throw 'Link/bridge hardware delivery missing.' }
            Copy-Item -LiteralPath $serial -Destination "$directory/link-bridge$depth-$firmwareTag-serial.log" -Force
        }
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode INTx -IntxShared -Uefi:$uefi
        $tag='128-shared'+$(if ($uefi) {'-uefi'} else {''})
        Copy-Item -LiteralPath "$script:Build/phase6a-usb-$tag-serial.log" -Destination "$directory/shared-$firmwareTag-serial.log" -Force
        foreach ($case in @('missing','malformed','unsupported','conflict','bad-length')) { & "$PSScriptRoot/RoutingNegative.ps1" -Case $case -Uefi:$uefi }
        foreach ($mode in @('MSI','MSIX','Both')) {
            & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode $mode -Uefi:$uefi
            $tag="128-$mode"+$(if ($uefi) {'-uefi'} else {''})
            Copy-Item -LiteralPath "$script:Build/phase6a-usb-$tag-serial.log" -Destination "$directory/preference-$mode-$firmwareTag-serial.log" -Force
        }
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -RoutingFixture "$directory/fixtures/malformed.aml" -Uefi:$uefi
        $tag='128-Both-fixture'+$(if ($uefi) {'-uefi'} else {''})
        Copy-Item -LiteralPath "$script:Build/phase6a-usb-$tag-serial.log" -Destination "$directory/preference-bad-AML-$firmwareTag-serial.log" -Force
    }
    @{status='PASS';scope=$(if ($RuntimeOnly) {'Phase6B3 focused tests'} else {'Phase0-6B3 full chain'});firmware=@('BIOS','UEFI');syntheticOnly=$false} | ConvertTo-Json | Set-Content "$directory/results.json"
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
Write-Host 'PASS: Phase6B3 selected test scope, live ACPI/IOAPIC PCI INTx and unchanged message preference.'
