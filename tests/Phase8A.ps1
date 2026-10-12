param([switch]$SkipRegression)
. "$PSScriptRoot/../scripts/Common.ps1"
$dir="$script:Build/verification/phase8a"; New-Item -ItemType Directory -Force $dir | Out-Null
$transcript=if ($SkipRegression) {'suite-acceptance.log'} else {'suite.log'}
Start-Transcript -Path "$dir/$transcript" -Force | Out-Null
try {
    & "$PSScriptRoot/SnapshotFsHost.ps1"; if (!$?) { throw 'Snapshot core host failed.' }
    & "$PSScriptRoot/SxfsVfsHost.ps1"; if (!$?) { throw 'Adapter/VFS host failed.' }
    & "$PSScriptRoot/Fat32Host.ps1"; if (!$?) { throw 'FAT32 host failed.' }
    & "$PSScriptRoot/StorageHost.ps1"; if (!$?) { throw 'Storage host failed.' }
    & "$PSScriptRoot/PhysicalBlockHost.ps1"; if (!$?) { throw 'Physical guards failed.' }
    & "$PSScriptRoot/PowerSyncHost.ps1"; if (!$?) { throw 'Power sync host failed.' }
    & "$script:Root/scripts/Build.ps1" -Phase8A -BootCheckpoint 0; if (!$?) { throw 'Isolated kernel build failed.' }
    & "$script:Root/scripts/New-Image.ps1" -Phase8A; if (!$?) { throw 'Isolated image build failed.' }
    & "$PSScriptRoot/Phase8AQemu.ps1"; if (!$?) { throw 'QEMU acceptance failed.' }
    if (!$SkipRegression) {
        & "$PSScriptRoot/VfsRegression.ps1"; if (!$?) { throw 'VFS/scheduler/process regression failed.' }
        & "$PSScriptRoot/Phase8AQemu.ps1" -Production; if (!$?) { throw 'Ordinary kernel protection failed.' }
        & "$PSScriptRoot/Interactive.ps1" -MemoryMiB 128; if (!$?) { throw 'Shell/TTY regression failed.' }
        & "$PSScriptRoot/Fat32Qemu.ps1"; if (!$?) { throw 'Read-only FAT32 guest failed.' }
        & "$PSScriptRoot/Phase7E.ps1" -SkipBuild; if (!$?) { throw 'Power regression failed.' }
    }
    Write-Host 'PASS: executed Phase8A acceptance. See results.json and suite.log for exact scope.'
} finally {
    # Leave the default workspace artifact protected; isolated evidence is copied
    # under verification/phase8a/artifacts before regressions replace it.
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1"
    Stop-Transcript | Out-Null
}
