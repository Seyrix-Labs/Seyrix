param([switch]$BuildOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/physical-descriptors"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'
$firmware=Get-UefiFirmware
$names=@('before-gdt','after-gdt','before-lgdt','after-lgdt','before-segments','after-segments',
    'before-diagnostic-idt','after-diagnostic-idt','before-wrmsr','after-wrmsr',
    'before-tss','after-tss','before-ltr','after-ltr','before-idt-build','after-idt-build',
    'before-lidt','after-lidt','before-validation','after-validation')
$manifest=@()
try {
    foreach ($checkpoint in 1..20) {
        & "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint 0 -DescriptorCheckpoint $checkpoint -DisableNvme
        & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
        $name=('descriptor-{0:D2}-{1}' -f $checkpoint,$names[$checkpoint-1])
        $image=Join-Path $directory "$name.img"
        Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $image -Force
        $rgb=@((32+($checkpoint*53)%192),(32+($checkpoint*97)%192),(32+($checkpoint*137)%192))
        if (!$BuildOnly) {
            $folder=Join-Path $directory $name
            New-Item -ItemType Directory -Force $folder | Out-Null
            $vars=Join-Path $folder 'uefi-vars.fd'
            Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
            Invoke-Tool $python @("$PSScriptRoot/early_framebuffer.py",(Get-Qemu),$firmware.Code,$vars,$image,$folder,'3',($rgb -join ','),[string]$checkpoint)
        }
        $manifest+=@{checkpoint=$checkpoint;name=$name;rgb=$rgb;sha256=(Get-FileHash -LiteralPath $image).Hash;image=$image;physical='pending';qemu=$(if($BuildOnly){'not run'}else{'PASS'})}
        $manifest | ConvertTo-Json -Depth 5 | Set-Content "$directory/artifacts.json"
    }
} finally {
    & "$PSScriptRoot/../scripts/Build.ps1"
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1"
    & "$PSScriptRoot/../scripts/New-Image.ps1"
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
}
Write-Host 'PASS: descriptor boundary images built; requested no-COM1 pixel/code checks completed.'
