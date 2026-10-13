param([switch]$HostOnly,[switch]$Qemu,[switch]$SkipRegression,[ValidatePattern('^phase8g(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8g')
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/$EvidenceName"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
if ($HostOnly -and $Qemu) { throw 'Choose HostOnly or Qemu, not both.' }
# Existing historical runners have fixed host output paths. Preserve their exact
# files, capture this run separately, and restore originals even on failure.
function Invoke-PreservedHost {
    param([string]$Name,[string[]]$Directories,[scriptblock]$Work)
    $saved=@();$original=@{};$backup="$directory/.active-host-backups/$Name-$PID";$current="$directory/regressions/$Name"
    New-Item -ItemType Directory -Force $backup,$current | Out-Null
    foreach ($relative in $Directories) {
        $target=Join-Path $script:Build "verification/$relative"
        if(Test-Path $target) {
            foreach($file in Get-ChildItem $target -File) {
                $key="$relative/$($file.Name)";$copy=Join-Path $backup $key
                New-Item -ItemType Directory -Force (Split-Path $copy) | Out-Null
                Copy-Item -LiteralPath $file.FullName -Destination $copy
                $saved+=@{path=$file.FullName;copy=$copy;hash=(Get-FileHash $file.FullName).Hash};$original[$file.FullName]=$true
            }
        }
    }
    try { & $Work } finally {
        $restored=$false
        try {
            foreach($relative in $Directories) {
                $target=Join-Path $script:Build "verification/$relative"
                if(Test-Path $target) {
                    foreach($file in Get-ChildItem $target -File) {
                        $copy=Join-Path $current "$relative/$($file.Name)"
                        New-Item -ItemType Directory -Force (Split-Path $copy) | Out-Null
                        Copy-Item -LiteralPath $file.FullName -Destination $copy
                        if(!$original.ContainsKey($file.FullName)) { Remove-Item -LiteralPath $file.FullName }
                    }
                }
            }
            foreach($item in $saved) {
                Copy-Item -LiteralPath $item.copy -Destination $item.path -Force
                if((Get-FileHash $item.path).Hash -ne $item.hash) {throw 'Historical host evidence restoration mismatch.'}
            }
            $restored=$true
        } finally {
            # Backup copies are needed only until restoration completes. Keep the
            # compact logs and JSON results, but discard reproducible disk/capture files.
            if ($restored) {
                foreach($file in Get-ChildItem -LiteralPath $backup -File -Recurse -Force -ErrorAction SilentlyContinue) {
                    Remove-Item -LiteralPath $file.FullName -Force
                }
            }
            foreach($file in Get-ChildItem -LiteralPath $current -File -Recurse -Force -ErrorAction SilentlyContinue | Where-Object {$_.Extension -in @('.img','.ppm')}) {
                Remove-Item -LiteralPath $file.FullName -Force
            }
        }
    }
}
$rootBackup="$directory/prior-root-logs"
if(!(Test-Path $rootBackup)) {
    New-Item -ItemType Directory $rootBackup | Out-Null
    Get-ChildItem $script:Build -File | Where-Object {$_.Extension -in @('.json','.log')} | Copy-Item -Destination $rootBackup
}
$summary=@{status='RUNNING';fullRegressionExecuted=$false;hostOnly=$HostOnly.IsPresent;physicalStorageTouched=$false;memoryProfiles=@()}
Start-Transcript -Path "$directory/suite.log" -Force | Out-Null
$summary | ConvertTo-Json -Depth 7 | Set-Content "$directory/runner-summary.json"
try {
    & "$PSScriptRoot/Phase8GHost.ps1" -EvidenceName $EvidenceName
    if(!$HostOnly) {
        & "$script:Root/scripts/Build.ps1"
        foreach($app in @('ipcserver','ipcclient')) {
            & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/$app/main.c" -Output "$script:Build/$app.elf"
        }
        & "$script:Root/scripts/New-Image.ps1" -Phase8G
        foreach($file in @('seyrix-kernel.elf','seyrix.iso','kernel.map','initramfs.sxr','ipcserver.elf','ipcclient.elf','ipc_host.dll')) {
            Copy-Item -LiteralPath "$script:Build/$file" -Destination "$directory/$file" -Force
        }
        foreach($ram in @(64,128,256)) {
            Invoke-Tool $python @("$PSScriptRoot/phase8g_qemu.py",(Get-Qemu),[string]$ram,$EvidenceName)
            $summary.memoryProfiles+= $ram
        }
        # Isolated real Ring3 multiple-waiter and forced-cancellation fixture.
        & "$script:Root/scripts/Build.ps1" -Regression
        & "$script:Root/scripts/New-Image.ps1"
        Copy-Item "$script:Build/seyrix-kernel.elf" "$directory/lifecycle-kernel.elf" -Force
        Copy-Item "$script:Build/seyrix.iso" "$directory/lifecycle.iso" -Force
        foreach($ram in @(64,128,256)) {
            & "$PSScriptRoot/Smoke.ps1" -MemoryMiB $ram -TimeoutSeconds 120
            $serial=Get-Content "$script:Build/smoke-serial.log" -Raw
            if(!$serial.Contains('PASS: Phase8G eight real Ring3 send/receive waiters, wake-all, forced cancellation, deferred I/O cleanup and exact PMM/process/thread recovery.')) {throw 'Missing IPC lifecycle fixture acceptance.'}
            foreach($kind in @('serial','registers','qemu','stdout')) {Copy-Item "$script:Build/smoke-$kind.log" "$directory/lifecycle-$ram-$kind.log" -Force}
            Copy-Item "$script:Build/smoke-result.json" "$directory/lifecycle-$ram-result.json" -Force
        }
        if(!$SkipRegression) {
            & "$PSScriptRoot/Phase8F.ps1" -SkipRegression -EvidenceName phase8f-8g
            & "$PSScriptRoot/Phase8E.ps1" -SkipRegression -EvidenceName phase8e-8g
            & "$PSScriptRoot/Phase8D.ps1" -SkipRegression -EvidenceName phase8d-8g
            Invoke-PreservedHost 'graphics-scheduler' @('phase8f-optimization') { & "$PSScriptRoot/Phase8FOptimizationHost.ps1" }
            & "$PSScriptRoot/PhysicalOwnershipFence.ps1"
            & "$PSScriptRoot/PhysicalBlockHost.ps1"
            & "$PSScriptRoot/Fat32Host.ps1"
            Invoke-PreservedHost 'filesystem' @('phase8c') { & "$PSScriptRoot/SxfsV3Host.ps1"; & "$PSScriptRoot/SxfsV3VfsHost.ps1" }
            Invoke-PreservedHost 'power-sync' @('phase7e-power') { & "$PSScriptRoot/PowerSyncHost.ps1" }
            foreach($mode in @('INTx','MSI','MSIX')) { & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode $mode -EvidenceSuffix 8g }
            & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 1 -Hotplug -EvidenceSuffix 8g
            $summary.fullRegressionExecuted=$true
        }
    }
    $summary.status=if($HostOnly) {'HOST_PASS'} elseif($SkipRegression) {'IPC_PASS_REGRESSIONS_PENDING'} else {'PASS'}
} catch { $summary.status='FAIL';$summary.error=$_.Exception.Message;throw }
finally {
    try {
        if(!$HostOnly) {
            & "$script:Root/scripts/Build.ps1"
            & "$script:Root/scripts/New-Image.ps1"
            & "$PSScriptRoot/Inspect-Elf.ps1"
            & "$PSScriptRoot/Inspect-Initramfs.ps1"
            $map=Get-Content "$script:Build/kernel.map" -Raw
            if($map -match '\b(ipc_lifecycle_test|ipc_test_boot_receive|force_owner|sx_exec|sx_init|sxfs_prepare|block_write_owned|sxfs_commit_observe)\b') {throw 'Fixture or storage writer leaked into ordinary kernel.'}
            $summary.productionIsoSHA256=(Get-FileHash "$script:Build/seyrix.iso").Hash
            Copy-Item "$script:Build/seyrix.iso" "$directory/production.iso" -Force
            Copy-Item "$script:Build/seyrix-kernel.elf" "$directory/production-kernel.elf" -Force
        }
        Get-ChildItem "$script:Root/kernel","$script:Root/userland","$script:Root/scripts","$script:Root/tests" -Recurse -File |
            Where-Object {$_.Extension -in @('.c','.h','.S','.ld','.ps1','.py')} |
            ForEach-Object {@{path=$_.FullName.Substring($script:Root.Length+1);sha256=(Get-FileHash $_.FullName).Hash}} |
            ConvertTo-Json -Depth 4 | Set-Content "$directory/source-sha256.json"
        Get-ChildItem $directory -File | Where-Object {$_.Extension -in @('.elf','.iso','.sxr','.dll')} |
            ForEach-Object {@{path=$_.Name;sha256=(Get-FileHash $_.FullName).Hash}} |
            ConvertTo-Json | Set-Content "$directory/artifact-sha256.json"
    } catch {$summary.status='FAIL';$summary.restoreError=$_.Exception.Message;throw}
    finally {$summary | ConvertTo-Json -Depth 7 | Set-Content "$directory/runner-summary.json";Stop-Transcript | Out-Null}
}
Write-Host "Phase8G result: $($summary.status). Full configured regressions: $($summary.fullRegressionExecuted)."
