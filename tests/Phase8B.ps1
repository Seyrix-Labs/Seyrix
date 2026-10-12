param([switch]$SkipRegression)
. "$PSScriptRoot/../scripts/Common.ps1"
$dir="$script:Build/verification/phase8b"; New-Item -ItemType Directory -Force $dir | Out-Null
Start-Transcript -Path "$dir/suite.log" -Force | Out-Null
try {
    & "$PSScriptRoot/SxfsV2Host.ps1"; if (!$?) { throw 'V2 host failed.' }
    & "$PSScriptRoot/SxfsVfsHost.ps1" -Phase8B; if (!$?) { throw 'V2 adapter failed.' }
    & "$script:Root/scripts/Build.ps1" -Phase8B -BootCheckpoint 0; if (!$?) { throw 'V2 build failed.' }
    & "$script:Root/scripts/New-Image.ps1" -Phase8B; if (!$?) { throw 'V2 image failed.' }
    & "$PSScriptRoot/Phase8BQemu.ps1"; if (!$?) { throw 'V2 QEMU failed.' }
    if (!$SkipRegression) {
        & "$PSScriptRoot/Phase8A.ps1"; if (!$?) { throw 'Phase8A/regressions failed.' }
    }
    Write-Host 'PASS: Phase8B isolated acceptance; inspect suite.log for executed regression scope.'
} finally {
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
& "$PSScriptRoot/Phase8BQemu.ps1" -Production; if (!$?) { throw 'V2 ordinary-kernel protection failed.' }
