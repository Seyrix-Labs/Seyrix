param([switch]$SkipRegression, [ValidatePattern('^phase8e(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase8e')
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/$EvidenceName"
New-Item -ItemType Directory -Force $directory | Out-Null
# Preserve previous acceptance before existing regression runners refresh logs.
$prior="$directory/prior-acceptance"
if (!$SkipRegression -and !(Test-Path $prior)) {
    New-Item -ItemType Directory $prior | Out-Null
    foreach ($item in Get-ChildItem "$script:Build/verification" -Force) {
        if ($item.Name -notlike 'phase8e*' -and $item.Name -ne 'phase8d-8e') { Copy-Item -LiteralPath $item.FullName -Destination $prior -Recurse }
    }
}
Start-Transcript -Path "$directory/suite.log" -Force | Out-Null
$summary=@{status='RUNNING';fullRegressionRequested=(!$SkipRegression);fullRegressionExecuted=$false}
$summary | ConvertTo-Json | Set-Content "$directory/runner-summary.json"
try {
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/nativehello/main.c"
    & "$PSScriptRoot/Phase8EHost.ps1" -EvidenceName $EvidenceName
    & "$script:Root/scripts/New-Image.ps1" -Phase8E
    foreach ($name in @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','nativehello.elf','kernel.map','elf_host.dll')) {
        Copy-Item -LiteralPath "$script:Build/$name" -Destination "$directory/$name" -Force
    }
    Get-ChildItem "$script:Root/kernel","$script:Root/userland","$script:Root/scripts","$script:Root/tests" -Recurse -File |
        Where-Object { $_.Extension -in @('.c','.h','.S','.ld','.ps1','.py') } |
        ForEach-Object { @{path=$_.FullName.Substring($script:Root.Length+1);sha256=(Get-FileHash $_.FullName).Hash} } |
        ConvertTo-Json -Depth 4 | Set-Content "$directory/source-sha256.json"
    @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','nativehello.elf','elf_host.dll') | ForEach-Object {
        @{path=$_;sha256=(Get-FileHash "$directory/$_").Hash}
    } | ConvertTo-Json | Set-Content "$directory/artifact-sha256.json"
    foreach ($ram in @(64,128,256)) { & "$PSScriptRoot/Phase8EQemu.ps1" -MemoryMiB $ram -EvidenceName $EvidenceName }
    if (!$SkipRegression) {
        & "$PSScriptRoot/Phase8D.ps1" -EvidenceName phase8d-8e
        if (!$?) { throw 'Phase8D and configured regressions failed.' }
        $summary.fullRegressionExecuted=$true
    }
    $summary.status='PASS'
} catch { $summary.status='FAIL'; $summary.error=$_.Exception.Message; throw }
finally {
    try {
        & "$script:Root/scripts/Build.ps1"
        & "$script:Root/scripts/New-Image.ps1"
        $summary.productionIsoSHA256=(Get-FileHash "$script:Build/seyrix.iso").Hash
        $map=Get-Content "$script:Build/kernel.map" -Raw
        if ($map -match '\b(sx_exec|sx_init|sxfs_prepare|block_write_owned|sxfs_commit_observe)\b') { throw 'SXFS leaked into ordinary kernel.' }
    } catch { $summary.status='FAIL'; $summary.restoreError=$_.Exception.Message; throw }
    finally {
        $summary | ConvertTo-Json -Depth 7 | Set-Content "$directory/runner-summary.json"
        Stop-Transcript | Out-Null
    }
}
Write-Host "PASS: Phase8E native application matrix; full configured regressions executed: $($summary.fullRegressionExecuted). Ordinary ISO restored."
