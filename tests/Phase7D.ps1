param([switch]$SkipPriorRegressions)
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$SkipPriorRegressions) {
    & "$PSScriptRoot/Phase7B.ps1"
    & "$PSScriptRoot/Phase7C1.ps1" -SkipPriorRegressions
    & "$PSScriptRoot/Phase7C2.ps1" -SkipPriorRegressions
    & "$PSScriptRoot/Phase7C3.ps1" -SkipPriorRegressions
    & "$PSScriptRoot/Phase6B2.ps1" -RuntimeOnly
}
& "$PSScriptRoot/StorageHost.ps1"
& "$PSScriptRoot/NvmeHost.ps1"
& "$PSScriptRoot/AhciHost.ps1"
& "$PSScriptRoot/UsbTopology.ps1"
& "$PSScriptRoot/VirtioHost.ps1"
try {
    foreach ($intx in @($false,$true)) {
        $irq=if ($intx) {'INTx'} else {'Default'}
        & "$PSScriptRoot/../scripts/Build.ps1" -Phase7D -BootCheckpoint 0 -NvmeIrq $irq -AhciIrq $irq
        & "$PSScriptRoot/../scripts/New-Image.ps1"
        foreach ($uefi in @($false,$true)) { foreach ($sector in @(512,4096)) {
            & "$PSScriptRoot/WritableStorageQemu.ps1" -Uefi:$uefi -Intx:$intx -Sector $sector
        } }
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}

