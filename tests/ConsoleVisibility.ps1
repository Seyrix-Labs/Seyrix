param([int[]]$Modes=@())
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/physical-console-visibility"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$firmware=Get-UefiFirmware
$names=@('ordinary-nvme-disabled','prompt-untouched','prompt-normal-marker','after-welcome-write','after-welcome-newline','after-prompt-write','trace-prompt-untouched','trace-normal-marker','trace-after-100-ticks')
$manifest=@()
if ($Modes.Count -and (Test-Path "$directory/artifacts.json")) { $manifest=@(Get-Content "$directory/artifacts.json" -Raw | ConvertFrom-Json -AsHashtable) }
if (!$Modes.Count) { $Modes=0..8 }
try {
    foreach ($mode in $Modes) {
        & "$PSScriptRoot/../scripts/Build.ps1" -ConsoleVisibility $mode -DisableNvme
        & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
        $name=('console-{0:D2}-{1}' -f $mode,$names[$mode])
        $image=Join-Path $directory "$name.img"
        Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination $image -Force
        Copy-Item -LiteralPath "$script:Build/seyrix-kernel.elf" -Destination "$directory/$name.elf" -Force
        Copy-Item -LiteralPath "$script:Build/kernel.map" -Destination "$directory/$name.map" -Force
        $folder=Join-Path $directory $name
        New-Item -ItemType Directory -Force $folder | Out-Null
        $vars=Join-Path $folder 'uefi-vars.fd'
        Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
        Invoke-Tool $python @("$PSScriptRoot/console_visibility.py",(Get-Qemu),$firmware.Code,$vars,$image,"$directory/$name.elf",$folder,[string]$mode)
        $manifest=@($manifest | Where-Object {$_.mode -ne $mode})
        $manifest+=@{mode=$mode;name=$name;image=$image;sha256=(Get-FileHash -LiteralPath $image).Hash;qemu='PASS';physical='pending';nvmeDisabled=$true;earlyFramebuffer=$false;startupCheckpoint=0;trace=($mode -ge 6);frozen=($mode -ne 0);marker=($mode -in @(2,7))}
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
Write-Host 'PASS: ordinary control and eight console freeze variants; normal deliverables restored.'
