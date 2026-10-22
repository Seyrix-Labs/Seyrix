. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
$flags=@('--target=x86_64-pc-windows-msvc','-DSEYRIX_VGPU_HOST_TEST','-DSEYRIX_VIRTIO_GPU_TEST','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O1','-Wall','-Wextra','-Werror','-Wpedantic','-I',"$script:Root/kernel/include",'-I',"$script:Root/tests")
foreach ($source in @('kernel/core/string.c','kernel/memory/pmm.c','kernel/memory/dma.c','kernel/drivers/virtio_gpu_protocol.c','kernel/drivers/virtio_gpu.c','tests/virtio_gpu_driver_host.c')) {
    $object=Join-Path $script:Build ('virtio_gpu_driver_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang ($flags+@('-c',"$script:Root/$source",'-o',$object))
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/virtio_gpu_driver_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/virtio_gpu_driver_host.py")
