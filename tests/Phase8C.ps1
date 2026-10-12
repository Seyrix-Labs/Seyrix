param([switch]$SkipRegression)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/phase8c"; New-Item -ItemType Directory -Force $directory | Out-Null
$backup="$directory/prior-acceptance"; New-Item -ItemType Directory -Force $backup | Out-Null
foreach ($phase in @('phase8a','phase8b')) { if (!(Test-Path "$backup/$phase")) { Copy-Item -LiteralPath "$script:Build/verification/$phase" -Destination "$backup/$phase" -Recurse } }
Start-Transcript -Path "$directory/suite.log" -Force | Out-Null
try {
    & "$PSScriptRoot/SxfsV3Host.ps1"; if (!$?) { throw 'V3 core host failed.' }
    & "$PSScriptRoot/SxfsV3VfsHost.ps1"; if (!$?) { throw 'V3 VFS host failed.' }
    & "$script:Root/scripts/Build.ps1" -Phase8C -BootCheckpoint 0; if (!$?) { throw 'V3 kernel failed.' }
    & "$script:Root/scripts/New-Image.ps1" -Phase8C; if (!$?) { throw 'V3 image failed.' }
    & "$PSScriptRoot/Phase8CQemu.ps1"; if (!$?) { throw 'V3 QEMU failed.' }
    & "$PSScriptRoot/Phase8CLiveQemu.ps1"; if (!$?) { throw 'V3 live interruption failed.' }
    if (!$SkipRegression) { & "$PSScriptRoot/Phase8B.ps1"; if (!$?) { throw 'Historical regression failed.' } }
} finally {
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
& "$PSScriptRoot/Phase8CQemu.ps1" -Production; if (!$?) { throw 'V3 ordinary protection failed.' }
$map=Get-Content -LiteralPath "$script:Build/kernel.map" -Raw
if ($map -match '\b(sx_exec|sx_init|sxfs_prepare|block_write_owned|sxfs_commit_observe)\b') { throw 'SXFS leaked into ordinary kernel.' }
Write-Host 'PASS: Phase8C isolated core/VFS/native/persistence/live interruption and production protection. See suite.log for exact regression scope.'
