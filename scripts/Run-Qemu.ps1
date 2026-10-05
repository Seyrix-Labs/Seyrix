. "$PSScriptRoot/Common.ps1"
if (!(Test-Path -LiteralPath "$script:Build/seyrix.iso")) { throw 'Create the ISO first: .\scripts\New-Image.ps1' }
Invoke-Tool (Get-Qemu) @('-machine', 'q35', '-accel', 'tcg', '-m', '128M', '-smp', '1',
    '-cdrom', "$script:Build/seyrix.iso", '-boot', 'd', '-display', 'none',
    '-serial', 'stdio', '-monitor', 'none', '-no-reboot', '-no-shutdown')
