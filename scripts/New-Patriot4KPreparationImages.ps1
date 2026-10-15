# Local regular-file artifacts only. No media flashing, hardware execution or grant.
. "$PSScriptRoot/Common.ps1"
$destination=Join-Path $script:Build ('patriot-4k-preparation-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $destination -Force | Out-Null
$source=Join-Path $destination 'source'
New-Item -ItemType Directory -Path "$source/build" -Force | Out-Null
foreach ($name in @('kernel','scripts','tests','tools','userland','docs')) { Copy-Item -LiteralPath "$script:Root/$name" -Destination $source -Recurse }
# Compile/test the retained source snapshot so artifact provenance is fixed.
foreach ($test in @('Patriot4KHost','Patriot4KSuccessHost','Patriot4KAhciHost','Patriot4KVerifyHost','PhysicalAcceptanceHost','AhciAcceptanceHost','PartitionPreflightHost','StorageHost','AhciHost','PowerSyncHost')) {
    & "$source/tests/$test.ps1"
}
foreach ($mode in @('candidate','verifier')) {
    $arguments=@{BootCheckpoint=0;PhysicalBootTrace=$true}
    if ($mode -eq 'candidate') { $arguments.Patriot4KCandidate=$true }
    else { $arguments.Patriot4KVerifier=$true }
    & "$source/scripts/Build.ps1" @arguments
    & "$source/scripts/New-UsbImage.ps1"
    & "$source/tests/Inspect-UsbImage.ps1" -NegativeControls
    $directory=Join-Path $destination $mode
    New-Item -ItemType Directory -Path $directory | Out-Null
    foreach ($file in @('seyrix-usb.img','seyrix-kernel.elf','kernel.map')) {
        Copy-Item -LiteralPath "$source/build/$file" -Destination "$directory/$file"
    }
    Copy-Item -LiteralPath "$source/kernel/include/seyrix/physical_acceptance.h" -Destination "$directory/profile.h"
    $hash=(Get-FileHash -Algorithm SHA256 -LiteralPath "$directory/seyrix-usb.img").Hash
    "$hash  seyrix-usb.img" | Set-Content -Encoding ascii -LiteralPath "$directory/seyrix-usb.img.sha256"
}
& "$source/tests/Patriot4KFence.ps1" -ArtifactDirectory $destination
$firmware=Get-UefiFirmware
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
foreach ($mode in @('candidate','verifier')) {
    Invoke-Tool $python @("$source/tests/patriot_4k_qemu.py",'--mode',$mode,'--qemu',(Get-Qemu),'--image',"$destination/$mode/seyrix-usb.img",'--code',$firmware.Code,'--vars',$firmware.Vars,'--out',"$destination/verification-$mode")
}
Copy-Item -LiteralPath "$source/docs/patriot-4k-scratch-reservation.json" -Destination $destination
[ordered]@{profile='7D-20261014-4K-PREP1';first=468861000;last=468861007;bytes=4096;reservationActive=$false;executableGrant=$false;physicalWrite='NOT RUN';physicalFlush='NOT RUN';physicalPersistence='NOT RUN';tests='HOST AND QEMU PASS';candidate='COMPILE-TIME BLOCKED';verifier='READ-ONLY; MATCH ALONE IS INCONCLUSIVE'} | ConvertTo-Json | Set-Content -LiteralPath "$destination/manifest.json"
Write-Host "Prepared blocked candidate and read-only verifier: $destination"
