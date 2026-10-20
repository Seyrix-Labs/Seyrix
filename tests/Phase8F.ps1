param([switch]$SkipRegression,[ValidatePattern('^phase8f(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8f',[switch]$SnapshotPriorEvidence)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/$EvidenceName"
New-Item -ItemType Directory -Force $directory | Out-Null
$prior="$directory/prior-acceptance"
if (!$SkipRegression -and !(Test-Path $prior)) {
    $items = @(Get-ChildItem "$script:Build/verification" -Directory | Where-Object { $_.Name -notlike 'phase8f*' })
    $rootLogs = @(Get-ChildItem $script:Build -File | Where-Object { $_.Extension -in @('.json','.log') })
    if ($SnapshotPriorEvidence) {
        New-Item -ItemType Directory $prior | Out-Null
        foreach ($item in $items) { Copy-Item -LiteralPath $item.FullName -Destination $prior -Recurse }
        if ($rootLogs.Count) {
            New-Item -ItemType Directory "$prior/root-logs" | Out-Null
            $rootLogs | Copy-Item -Destination "$prior/root-logs"
        }
    } else {
        $inventory = foreach ($item in @($items) + @($rootLogs)) {
            $files = if ($item.PSIsContainer) { @(Get-ChildItem -LiteralPath $item.FullName -File -Force -Recurse) } else { @($item) }
            $fileCount = @($files).Count
            [pscustomobject]@{
                path = $item.FullName.Substring($script:Root.Length + 1)
                files = $fileCount
                bytes = [int64](($files | Measure-Object -Property Length -Sum).Sum)
                lastWriteUtc = $item.LastWriteTimeUtc.ToString('o')
            }
        }
        [pscustomobject]@{ mode='reference-only'; entries=@($inventory) } |
            ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$directory/prior-acceptance-manifest.json"
    }
}
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Start-Transcript -Path "$directory/suite.log" -Force | Out-Null
$summary=@{status='RUNNING';fullRegressionRequested=(!$SkipRegression);fullRegressionExecuted=$false}
try {
    & "$PSScriptRoot/Phase8FHost.ps1" -EvidenceName $EvidenceName
    & "$script:Root/scripts/Build.ps1" -GraphicsTest
    & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/graphicsdemo/main.c" -Output "$script:Build/graphicsdemo.elf"
    & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/ipcclient/main.c" -Output "$script:Build/ipcclient.elf"
    & "$script:Root/scripts/New-Image.ps1" -Phase8F
    foreach ($name in @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','graphicsdemo.elf','ipcclient.elf','kernel.map','graphics_host.dll','usb_host.dll','console_host.dll')) {
        Copy-Item -LiteralPath "$script:Build/$name" -Destination "$directory/$name" -Force
    }
    Get-ChildItem "$script:Root/kernel","$script:Root/userland","$script:Root/scripts","$script:Root/tests" -Recurse -File |
        Where-Object { $_.Extension -in @('.c','.h','.S','.ld','.ps1','.py') } |
        ForEach-Object { @{path=$_.FullName.Substring($script:Root.Length+1);sha256=(Get-FileHash $_.FullName).Hash} } |
        ConvertTo-Json -Depth 4 | Set-Content "$directory/source-sha256.json"
    @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','graphicsdemo.elf','ipcclient.elf','graphics_host.dll','usb_host.dll','console_host.dll') | ForEach-Object {
        @{path=$_;sha256=(Get-FileHash "$directory/$_").Hash}
    } | ConvertTo-Json | Set-Content "$directory/artifact-sha256.json"
    foreach ($ram in @(64,128,256)) { Invoke-Tool $python @("$PSScriptRoot/phase8f_qemu.py",(Get-Qemu),[string]$ram,$EvidenceName) }
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1" -Phase8F
    $ordinaryName=if ($EvidenceName -eq 'phase8f') { 'phase8f-ordinary' } else { "$EvidenceName-ordinary" }
    $ordinary="$script:Build/verification/$ordinaryName"
    New-Item -ItemType Directory -Force $ordinary | Out-Null
    foreach ($name in @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','graphicsdemo.elf')) {
        Copy-Item -LiteralPath "$script:Build/$name" -Destination "$ordinary/$name" -Force
    }
    Invoke-Tool $python @("$PSScriptRoot/phase8f_qemu.py",(Get-Qemu),'128',$ordinaryName,'ordinary')
    if (!$SkipRegression) {
        & "$PSScriptRoot/Phase8E.ps1" -SkipRegression -EvidenceName phase8e-8f
        & "$PSScriptRoot/Phase8D.ps1" -EvidenceName phase8d-8f
        foreach ($mode in @('INTx','MSI','MSIX')) { & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode $mode }
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 1 -Hotplug
        $summary.fullRegressionExecuted=$true
    }
    $summary.status='PASS'
} catch { $summary.status='FAIL';$summary.error=$_.Exception.Message;throw }
finally {
    try {
        & "$script:Root/scripts/Build.ps1"
        & "$script:Root/scripts/New-Image.ps1"
        & "$PSScriptRoot/Inspect-Elf.ps1"
        & "$PSScriptRoot/Inspect-Initramfs.ps1"
        $map=Get-Content "$script:Build/kernel.map" -Raw
        if ($map -match '\b(force_owner|sx_exec|sx_init|sxfs_prepare|block_write_owned|sxfs_commit_observe)\b') { throw 'Test fixture or isolated storage writer leaked into ordinary kernel.' }
        $summary.productionIsoSHA256=(Get-FileHash "$script:Build/seyrix.iso").Hash
    } catch {$summary.status='FAIL';$summary.restoreError=$_.Exception.Message;throw}
    finally {$summary | ConvertTo-Json -Depth 6 | Set-Content "$directory/runner-summary.json";Stop-Transcript | Out-Null}
}
Write-Host "PASS: Phase8F graphics/input/pixel/recovery matrix. Configured regressions executed: $($summary.fullRegressionExecuted)."
