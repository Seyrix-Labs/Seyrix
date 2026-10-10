# Dedicated source snapshot; normal shell, no destructive flags or tests.
. "$PSScriptRoot/Common.ps1"
$destination=Join-Path $script:Build ('physical-console-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
$stage=Join-Path $destination 'source'
New-Item -ItemType Directory -Force "$stage/build" | Out-Null
foreach ($name in @('kernel','scripts','tests','userland','tools','docs')) { Copy-Item -LiteralPath (Join-Path $script:Root $name) -Destination $stage -Recurse }
& "$stage/tests/ConsoleHost.ps1"
& "$stage/scripts/Build.ps1" -BootCheckpoint 0
& "$stage/tests/Inspect-Elf.ps1"
& "$stage/tests/Inspect-Initramfs.ps1"
$map=Get-Content -LiteralPath "$stage/build/kernel.map" -Raw
if ($map -match '\b(storage_writetest|storage_write_scratch|ahci_physical_writetest|tty_physical_confirmation|block_physical_authorize|ahci_authorization_report)\b') { throw "Destructive/test-only entry point in normal console image: $($Matches[0])" }
$kernel=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$stage/build/seyrix-kernel.elf"))
if ($kernel.Contains('PATRIOT BURST DESTRUCTIVE WRITE TEST')) { throw 'Destructive confirmation phrase present.' }
& "$stage/scripts/New-UsbImage.ps1"
& "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
$image=Join-Path $destination 'seyrix-console-validation-x64-uefi.img'
Copy-Item -LiteralPath "$stage/build/seyrix-usb.img" -Destination $image
Copy-Item -LiteralPath "$stage/build/kernel.map" -Destination "$destination/kernel.map"
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
"$hash  $([IO.Path]::GetFileName($image))" | Set-Content -LiteralPath "$image.sha256" -Encoding ascii
$sourceHashes=@()
foreach ($folder in @('kernel','scripts','tests','userland')) {
    Get-ChildItem -LiteralPath "$stage/$folder" -Recurse -File | Where-Object {$_.Extension -in @('.c','.h','.S','.ps1','.py','.ld')} | ForEach-Object {
        $sourceHashes+=[ordered]@{path=$_.FullName.Substring($stage.Length+1);sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
    }
}
[ordered]@{
    image=$image;sha256=$hash;bytes=(Get-Item -LiteralPath $image).Length
    boot='128 MiB raw GPT/FAT32 ESP; x64 UEFI removable-media loader'
    mode='normal interactive shell; consolebench and consolehistory; BootCheckpoint 0'
    buildFlags=@('BootCheckpoint=0','Test=Normal','no Regression','no Phase7D','no PhysicalStorageWriteTest','no PhysicalAuthorizationDiagnostic')
    io='Normal boot retains ordinary storage discovery/read paths. Console commands never call storage; no destructive entry points are linked.'
    framebufferMapping='Existing verified UC PAT slot; PAT/MTRR unchanged'
    history='2000 retained rows behind live viewport; bounded preallocation at owned-paging boot'
    physicalHardwareResult='PENDING; not booted on physical hardware'
    destructiveImagesModified=$false;ordinaryBuildOutputsModified=$false
    gitBase=(& git -C $script:Root rev-parse HEAD);sourceSnapshot=$stage;sourceHashes=$sourceHashes
    kernelSha256=(Get-FileHash -LiteralPath "$stage/build/seyrix-kernel.elf" -Algorithm SHA256).Hash
    initramfsSha256=(Get-FileHash -LiteralPath "$stage/build/initramfs.sxr" -Algorithm SHA256).Hash
    instructions='docs/physical-console-validation.md'
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$destination/manifest.json" -Encoding utf8
Write-Host "Artifact: $image"
Write-Host "SHA256: $hash"
