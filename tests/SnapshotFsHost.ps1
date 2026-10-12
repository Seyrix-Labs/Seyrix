. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
# Verify both freestanding compatibility and the production compilation fence.
$probe=Join-Path $script:Build 'snapshotfs_fixture_elf.o'
Invoke-Tool $tools.Clang @('--target=x86_64-unknown-none-elf','-ffreestanding','-fno-stack-protector','-mno-red-zone','-mgeneral-regs-only','-std=c17','-Wall','-Wextra','-Werror','-Wpedantic','-DSEYRIX_FS_FIXTURE=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/kernel/fs/snapshotfs.c",'-o',$probe)
$fenceOutput = & $tools.Clang '--target=x86_64-unknown-none-elf' '-ffreestanding' '-std=c17' '-I' "$script:Root/kernel/include" '-c' "$script:Root/kernel/fs/snapshotfs.c" '-o' "$script:Build/snapshotfs_forbidden.o" 2>&1
if ($LASTEXITCODE -eq 0 -or ($fenceOutput -join "`n") -notmatch 'snapshotfs is restricted') { throw 'Production fixture fence did not reject compilation.' }
Write-Host 'PASS: freestanding ELF compilation; production fixture fence rejects missing opt-in'
foreach ($source in @('kernel/fs/snapshotfs.c','tests/snapshotfs_host.c')) {
    $object=Join-Path $script:Build ('snapshotfs_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-DSEYRIX_FS_FIXTURE=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/snapshotfs_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/snapshotfs_host.py")
