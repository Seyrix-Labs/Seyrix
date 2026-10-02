. "$PSScriptRoot/Common.ps1"
$tools = Get-KernelTools
New-Item -ItemType Directory -Force $script:Build | Out-Null
$tools | ConvertTo-Json | Set-Content -LiteralPath "$script:Build/toolchain.json" -Encoding UTF8
Write-Host 'Configured freestanding x86_64-unknown-none-elf kernel (C17).'
