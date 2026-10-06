. "$PSScriptRoot/../scripts/Common.ps1"
New-Item -ItemType Directory -Force "$script:Build/verification" | Out-Null
& "$PSScriptRoot/../scripts/Build.ps1" -Regression
& "$PSScriptRoot/Inspect-Elf.ps1"
& "$PSScriptRoot/../scripts/New-Image.ps1"
& "$PSScriptRoot/Smoke.ps1" -Framebuffer Displayed -Screenshot "$script:Build/verification/framebuffer.ppm"
Copy-Item -LiteralPath "$script:Build/smoke-serial.log" -Destination "$script:Build/verification/framebuffer-serial.log"
& "$PSScriptRoot/Smoke.ps1" -NoVga -Framebuffer Unavailable
Copy-Item -LiteralPath "$script:Build/smoke-serial.log" -Destination "$script:Build/verification/no-framebuffer-serial.log"
Write-Host 'PASS: framebuffer drawing and no-VGA serial fallback, full Phase 0-4 normal boot checks.'
