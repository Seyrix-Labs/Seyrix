param()
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/phase8f-optimization"
New-Item -ItemType Directory -Force $directory | Out-Null
$python=if($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Start-Transcript -Path "$directory/regression-tail.log" -Force | Out-Null
try {
    & "$PSScriptRoot/Phase8FOptimizationHost.ps1"
    & "$script:Root/scripts/Build.ps1" -GraphicsTest
    & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/graphicsdemo/main.c" -Output "$script:Build/graphicsdemo.elf"
    & "$script:Root/scripts/Build-App.ps1" -Source "$script:Root/userland/apps/ipcclient/main.c" -Output "$script:Build/ipcclient.elf"
    & "$script:Root/scripts/New-Image.ps1" -Phase8F
    Invoke-Tool $python @("$PSScriptRoot/phase8f_qemu.py",(Get-Qemu),'128','phase8f-optimization-loaded','fixture','load')
    & "$script:Root/scripts/Build.ps1" -Regression
    & "$script:Root/scripts/New-Image.ps1"
    & "$PSScriptRoot/Smoke.ps1" -MemoryMiB 128 -TimeoutSeconds 120
    foreach($kind in @('serial','registers','qemu')) {
        Copy-Item -LiteralPath "$script:Build/smoke-$kind.log" -Destination "$directory/scheduler-regression-$kind.log" -Force
    }
} finally {
    & "$script:Root/scripts/Build.ps1"
    & "$script:Root/scripts/New-Image.ps1" -Phase8F
    Stop-Transcript | Out-Null
}
Start-Transcript -Path "$directory/ordinary-tail.log" -Force | Out-Null
try {
    $ordinary="$script:Build/verification/phase8f-optimization-ordinary"
    New-Item -ItemType Directory -Force $ordinary | Out-Null
    foreach($name in @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','graphicsdemo.elf','kernel.map')) {
        Copy-Item -LiteralPath "$script:Build/$name" -Destination "$ordinary/$name" -Force
    }
    foreach($ram in @(64,128,256)) {
        Invoke-Tool $python @("$PSScriptRoot/phase8f_qemu.py",(Get-Qemu),"$ram",'phase8f-optimization-ordinary','ordinary','latency')
    }
    foreach($mode in @('INTx','MSI','MSIX')) {
        & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode $mode -EvidenceSuffix optimization
    }
    & "$PSScriptRoot/UsbKeyboard.ps1" -IrqMode Both -HubDepth 1 -Hotplug -EvidenceSuffix optimization
    & "$script:Root/scripts/New-UsbImage.ps1"
    & "$PSScriptRoot/Inspect-UsbImage.ps1" -NegativeControls
    $hash=(Get-FileHash "$script:Build/seyrix-usb.img").Hash
    & "$PSScriptRoot/UsbKeyboard.ps1" -UsbDisk -EvidenceSuffix optimization
    if((Get-FileHash "$script:Build/seyrix-usb.img").Hash -cne $hash) {throw 'Raw image changed during snapshot-backed QEMU boot.'}
    & "$PSScriptRoot/Inspect-Elf.ps1"
    & "$PSScriptRoot/Inspect-Initramfs.ps1" -Phase8F
    $map=Get-Content "$script:Build/kernel.map" -Raw
    if($map -match '\b(force_owner|graphics_cpu_load|latency_test_cpuid|sx_exec|sx_init|block_write_owned)\b') {throw 'Fixture or isolated storage writer leaked into ordinary kernel.'}
    Invoke-Tool $python @("$PSScriptRoot/phase8f_optimization_evidence.py")
} finally {Stop-Transcript | Out-Null}
