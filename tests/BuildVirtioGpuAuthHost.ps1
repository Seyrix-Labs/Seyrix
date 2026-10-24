. "$PSScriptRoot/../scripts/Common.ps1"

$tools = Get-KernelTools
$outputRoot = Join-Path $script:Build 'virtio-gpu-auth'
New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
$commonFlags = @(
    '--target=x86_64-pc-windows-msvc', '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-mno-stack-arg-probe', '-std=c17', '-O2',
    '-Wall', '-Wextra', '-Werror', '-Wpedantic',
    '-I', (Join-Path $script:Root 'kernel/include'),
    '-I', (Join-Path $script:Root 'kernel/third_party/monocypher'),
    '-I', (Join-Path $script:Root 'kernel/third_party/monocypher/src/optional')
)
$sources = @(
    'tests/virtio_gpu_auth_host.c',
    'kernel/drivers/virtio_gpu_auth.c',
    'kernel/third_party/monocypher/monocypher.c',
    'kernel/third_party/monocypher/monocypher-ed25519.c',
    'kernel/core/string.c'
)

foreach ($variant in @(
    @{ Name = 'signer'; Define = @('-DSEYRIX_VGPU_AUTH_HOST_LIBRARY=1', '-DSEYRIX_VGPU_AUTH_HOST_VERIFY=1'); Output = 'virtio_gpu_auth_signer.dll' },
    @{ Name = 'test'; Define = '-DSEYRIX_VGPU_AUTH_HOST_TEST=1'; Output = 'virtio_gpu_auth_test.dll' }
)) {
    $objects = @()
    foreach ($source in $sources) {
        $object = Join-Path $outputRoot ($variant.Name + '_' + ($source -replace '[/\\.]', '_') + '.obj')
        $arguments = @($commonFlags)
        if ($source -like 'kernel/third_party/monocypher/*') {
            $arguments += @('-ffunction-sections', '-fdata-sections')
        }
        if ($source -eq 'kernel/drivers/virtio_gpu_auth.c' -or
            $source -eq 'tests/virtio_gpu_auth_host.c') {
            $arguments += $variant.Define
        }
        Invoke-Tool $tools.Clang ($arguments + @('-c', (Join-Path $script:Root $source), '-o', $object))
        $objects += $object
    }
    $dll = Join-Path $script:Build $variant.Output
    Invoke-Tool $tools.Lld (@('-flavor', 'link', '/dll', '/noentry', '/nodefaultlib', "/out:$dll") + $objects)
}

Write-Host "Built host-only Ed25519 signer and verifier fixtures under $script:Build."
