. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/physical-frozen-framebuffer"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$firmware=Get-UefiFirmware
$names=@{4='descriptors-complete';5='boot-validation-complete';6='pmm-complete';7='mapping-prepared';8='cr3-safe-translations';9='translation-validation-complete';10='irq-subsystem-complete';11='pre-storage-continuation'}
$colors=@{4='0,255,0';5='0,255,255';6='0,80,255';7='128,0,255';8='255,0,255';9='255,255,255';10='0,128,128';11='0,128,0'}
$manifest=@()
try {
    foreach ($stage in @(5,7,9,11,4,6,8,10)) {
        & "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint $stage -DisableNvme
        & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
        $name=('stage-{0:D2}-{1}' -f $stage,$names[$stage])
        $image=Join-Path $directory "$name.img"
        Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $image -Force
        Copy-Item -LiteralPath "$script:Build/seyrix-kernel.elf" -Destination "$directory/$name.elf" -Force
        $folder=Join-Path $directory $name
        New-Item -ItemType Directory -Force $folder | Out-Null
        $vars=Join-Path $folder 'uefi-vars.fd'
        Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
        Invoke-Tool $python @("$PSScriptRoot/early_framebuffer.py",(Get-Qemu),$firmware.Code,$vars,$image,$folder,[string]$stage,$colors[$stage])
        $manifest+=@{stage=$stage;name=$name;rgb=$colors[$stage];sha256=(Get-FileHash -LiteralPath $image).Hash;image=$image;physical='pending';qemu='PASS';descriptorCheckpoint=0;nvmeDisabled=$true;freeze='CLI before paint; SFENCE then CLI/HLT before logging or continuation'}
        $manifest | ConvertTo-Json -Depth 5 | Set-Content "$directory/artifacts.json"
        $manifest | ForEach-Object { "$($_.sha256)  $($_.name).img" } | Set-Content "$directory/SHA256SUMS.txt"
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}
Write-Host 'PASS: independently frozen stages 4 through 11; normal deliverables restored.'
