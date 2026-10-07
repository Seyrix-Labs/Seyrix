param([int[]]$Checkpoints=@())
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/physical-startup-framebuffer"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$firmware=Get-UefiFirmware
$names=@('before-syscall','after-syscall','before-scheduler','after-scheduler',
    'before-preemption','before-initramfs','after-initramfs','before-tty',
    'before-console-reset','before-console-clear','after-console-clear','after-tty',
    'before-ps2','after-ps2','before-usb','after-usb',
    'before-fallback-clear','after-fallback-clear','before-shell-load','after-shell-load',
    'before-shell-launch','shell-thread-queued','before-ring3-entry','shell-ready')
$manifest=@()
if ($Checkpoints.Count -and (Test-Path "$directory/artifacts.json")) { $manifest=@(Get-Content "$directory/artifacts.json" -Raw | ConvertFrom-Json -AsHashtable) }
if (!$Checkpoints.Count) { $Checkpoints=@(@(24,12,6,18,22,2,4,7,16) + (1..24 | Where-Object {$_ -notin @(24,12,6,18,22,2,4,7,16)})) }
if ($Checkpoints | Where-Object {$_ -lt 1 -or $_ -gt 24}) { throw 'Checkpoint IDs must be 1..24.' }
try {
    # Coarse split images first; then all finer before/after boundaries.
    foreach ($checkpoint in $Checkpoints) {
        & "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint 0 -StartupCheckpoint $checkpoint -DisableNvme
        & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
        $name=('startup-{0:D2}-{1}' -f $checkpoint,$names[$checkpoint-1])
        $image=Join-Path $directory "$name.img"
        Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $image -Force
        Copy-Item -LiteralPath "$script:Build/seyrix-kernel.elf" -Destination "$directory/$name.elf" -Force
        $rgb=@((32+($checkpoint*53)%192),(32+($checkpoint*97)%192),(32+($checkpoint*137)%192))
        $folder=Join-Path $directory $name
        New-Item -ItemType Directory -Force $folder | Out-Null
        $vars=Join-Path $folder 'uefi-vars.fd'
        Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
        Invoke-Tool $python @("$PSScriptRoot/early_framebuffer.py",(Get-Qemu),$firmware.Code,$vars,$image,$folder,'11',($rgb -join ','),[string](0x1f00 -bor $checkpoint),'frozen')
        $manifest=@($manifest | Where-Object {$_.checkpoint -ne $checkpoint})
        $manifest+=@{checkpoint=$checkpoint;name=$name;rgb=$rgb;code=(0x1f00 -bor $checkpoint);sha256=(Get-FileHash -LiteralPath $image).Hash;image=$image;physical='pending';qemu='PASS';bootCheckpoint=0;descriptorCheckpoint=0;nvmeDisabled=$true;freeze='selected checkpoint only; CLI, active aperture validation, paint, SFENCE, CLI/HLT';normalStartup=$true}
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
Write-Host "PASS: $($Checkpoints.Count) frozen normal-startup checkpoints; NVMe disabled; normal deliverables restored."
