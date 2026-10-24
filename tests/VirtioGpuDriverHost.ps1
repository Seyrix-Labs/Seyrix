. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
$flags=@('--target=x86_64-pc-windows-msvc','-DSEYRIX_VGPU_HOST_TEST','-DSEYRIX_VGPU_AUTH_HOST_TEST=1','-DSEYRIX_VIRTIO_GPU_TEST','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O1','-Wall','-Wextra','-Werror','-Wpedantic','-I',"$script:Root/kernel/include",'-I',"$script:Root/tests",'-I',"$script:Root/kernel/third_party/monocypher")
$authSources=@('kernel/drivers/virtio_gpu_auth.c','kernel/third_party/monocypher/monocypher.c','kernel/third_party/monocypher/monocypher-ed25519.c','tests/virtio_gpu_auth_host.c')
foreach ($source in (@('kernel/core/string.c','kernel/memory/pmm.c','kernel/memory/dma.c','kernel/drivers/virtio_gpu_protocol.c','kernel/drivers/virtio_gpu.c','tests/virtio_gpu_driver_host.c') + $authSources)) {
    $object=Join-Path $script:Build ('virtio_gpu_driver_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang ($flags+@('-c',"$script:Root/$source",'-o',$object))
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/virtio_gpu_driver_host.dll")+$objects)

$displayObjects=@()
$displayFlags=$flags+@('-DSEYRIX_VGPU_DISPLAY_CORE_HOST_TEST','-DSEYRIX_DISPLAY_TEST=1')
foreach ($source in (@('kernel/core/string.c','kernel/memory/pmm.c','kernel/memory/dma.c','kernel/drivers/virtio_gpu_protocol.c','kernel/drivers/virtio_gpu.c','kernel/drivers/display.c','tests/virtio_gpu_driver_host.c') + $authSources)) {
    $object=Join-Path $script:Build ('virtio_gpu_display_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang ($displayFlags+@('-c',"$script:Root/$source",'-o',$object))
    $displayObjects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/virtio_gpu_display_host.dll")+$displayObjects)

$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/virtio_gpu_driver_host.py")
foreach ($scenario in @('normal-teardown','held-late-completion','bad-fence','bad-used-id','double-completion','process-exit-during-attach')) {
    Invoke-Tool $python @("$PSScriptRoot/virtio_gpu_driver_host.py",'display-core',$scenario)
}
Invoke-Tool $python @("$PSScriptRoot/virtio_gpu_driver_host.py",'atomic-registration')
