. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/fs/snapshotfs_v2.c','tests/sxfs_v2_host.c')) {
    $object=Join-Path $script:Build ('sxfs_v2_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-DSEYRIX_PHASE8B=1','-DSEYRIX_FS_FIXTURE=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Clang @('--target=x86_64-unknown-none-elf','-ffreestanding','-std=c17','-Wall','-Wextra','-Werror','-Wpedantic','-DSEYRIX_PHASE8B=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/kernel/fs/snapshotfs_v2.c",'-o',"$script:Build/sxfs_v2_elf.o")
$fence=& $tools.Clang '--target=x86_64-unknown-none-elf' '-ffreestanding' '-I' "$script:Root/kernel/include" '-c' "$script:Root/kernel/fs/snapshotfs_v2.c" '-o' "$script:Build/sxfs_v2_forbidden.o" 2>&1
if ($LASTEXITCODE -eq 0 -or ($fence -join "`n") -notmatch 'restricted') { throw 'V2 production fence failed.' }
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/sxfs_v2_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/sxfs_v2_host.py")
