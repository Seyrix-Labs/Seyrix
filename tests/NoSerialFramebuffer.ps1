. "$PSScriptRoot/../scripts/Common.ps1"
$python = if ($env:SEYRIX_PYTHON) { $env:SEYRIX_PYTHON } else { Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe' }
Invoke-Tool $python @("$PSScriptRoot/no_serial_framebuffer.py", (Get-Qemu), "$script:Build/seyrix.iso", "$script:Build/verification/framebuffer.ppm", "$script:Build/verification/no-serial-framebuffer.ppm")
