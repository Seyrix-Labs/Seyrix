# Builds only local regular-file artifacts. Never activates/flashes physical media.
. "$PSScriptRoot/Common.ps1"
$destination=Join-Path $script:Build ('phase7d-runbound-'+(Get-Date -Format 'yyyyMMdd-HHmmss'))
$stage=Join-Path $destination 'source'
New-Item -ItemType Directory -Path "$stage/build" -Force | Out-Null
foreach ($name in @('kernel','scripts','tests','tools','userland','docs')) { Copy-Item -LiteralPath "$script:Root/$name" -Destination $stage -Recurse }
foreach ($suite in @('PhysicalRunHost','PhysicalRunIntegrationHost','Patriot4KHost','Patriot4KAhciHost','Patriot4KVerifyHost','PhysicalAcceptanceHost','AhciAcceptanceHost','AhciHost','StorageHost','PartitionPreflightHost','PowerSyncHost')) {
    & "$stage/tests/$suite.ps1"
}
foreach ($mode in @('fixture-writer','fixture-verifier','release-writer','release-verifier')) {
    $arguments=@{BootCheckpoint=0;PhysicalBootTrace=$true}
    switch ($mode) {
        'fixture-writer' { $arguments.Patriot4KActivationFixture=$true }
        'fixture-verifier' { $arguments.Patriot4KActivationVerifierFixture=$true }
        'release-writer' { $arguments.Patriot4KActivation=$true }
        'release-verifier' { $arguments.Patriot4KActivationVerifier=$true }
    }
    & "$stage/scripts/Build.ps1" @arguments
    & "$stage/scripts/New-UsbImage.ps1"
    & "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
    $directory=Join-Path $destination $mode;New-Item -ItemType Directory -Path $directory | Out-Null
    foreach ($file in @('seyrix-usb.img','seyrix-kernel.elf','kernel.map')) { Copy-Item -LiteralPath "$stage/build/$file" -Destination $directory }
    $hash=(Get-FileHash -LiteralPath "$directory/seyrix-usb.img" -Algorithm SHA256).Hash
    "$hash  seyrix-usb.img" | Set-Content -LiteralPath "$directory/seyrix-usb.img.sha256" -Encoding ascii
}
& "$stage/tests/PhysicalRunFence.ps1" -ArtifactDirectory $destination
$firmware=Get-UefiFirmware
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$stage/tests/physical_run_qemu.py",'--qemu',(Get-Qemu),'--image',"$destination/fixture-writer/seyrix-usb.img",'--verifier-image',"$destination/fixture-verifier/seyrix-usb.img",'--code',$firmware.Code,'--vars',$firmware.Vars,'--out',"$destination/verification-qemu")
[ordered]@{profile='7D-20261014-4K-ACT1';first=468861000;count=8;bytes=4096;physicalArmed=$false;physicalWrite='NOT RUN';physicalFlush='NOT RUN';physicalPersistence='NOT RUN';imageHashAuthority='Off-disk approval tool hashes reviewed regular image; operator must verify actual boot media matches';ownership='Explicit exclusive run-bound attestation required; no automatic clearance';commitment='208-byte off-disk integrity record; separate verifier requires provenance attestation';host='PASS';qemu='PASS VIRTUAL FIXTURE ONLY'} | ConvertTo-Json | Set-Content -LiteralPath "$destination/manifest.json"
Write-Host "Run-bound artifacts: $destination"
