. "$PSScriptRoot/../scripts/Common.ps1"
$tools = Get-KernelTools
New-Item -ItemType Directory -Force $script:Build | Out-Null
$objects = @()
foreach ($source in @('kernel/firmware/acpi.c','kernel/interrupts/ioapic_model.c','tests/acpi_host.c')) {
    $object = Join-Path $script:Build (($source -replace '[/\\.]','_') + '.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects += $object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/acpi_host.dll") + $objects)
$python = if ($env:SEYRIX_PYTHON) { $env:SEYRIX_PYTHON } else { Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe' }
Invoke-Tool $python @("$PSScriptRoot/acpi_host.py")
