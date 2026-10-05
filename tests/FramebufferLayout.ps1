. "$PSScriptRoot/../scripts/Common.ps1"
$tools = Get-KernelTools
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc', '-ffreestanding', '-fno-stack-protector', '-O2', '-Wall', '-Wextra', '-Werror', '-I', "$script:Root/kernel/include", '-I', "$script:Root/kernel/include/third_party", '-c', "$PSScriptRoot/fb_layout_host.c", '-o', "$script:Build/fb_layout_host.obj")
Invoke-Tool $tools.Lld @('-flavor', 'link', '/dll', '/noentry', '/nodefaultlib', "/out:$script:Build/fb_layout_host.dll", "$script:Build/fb_layout_host.obj")
$python = if ($env:SEYRIX_PYTHON) { $env:SEYRIX_PYTHON } else { Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe' }
Invoke-Tool $python @("$PSScriptRoot/framebuffer_layout.py")
