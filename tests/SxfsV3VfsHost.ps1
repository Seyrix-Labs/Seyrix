
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@(); $checks=@()
$core='kernel/fs/snapshotfs_v3.c'
$versionFlags=@('-DSEYRIX_PHASE8C=1')
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/fs/vfs.c','kernel/fs/fat32.c',$core,'kernel/fs/sxfs_kernel.c','tests/sxfs_v3_vfs_host.c')) {
    $object=Join-Path $script:Build ('sxfs_v3_vfs_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang (@('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-Wpedantic','-DSEYRIX_PHASE8A=1','-DSEYRIX_FS_FIXTURE=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)+$versionFlags)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/sxfs_v3_vfs_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
foreach ($mode in @(0,1,2,3,4,5)) {
    $lastEvent=11
    $events=if ($mode -eq 2) {1..$lastEvent} else {@(0)}
    $kinds=if ($mode -eq 2) {@(0,1)} else {@(0)}
    foreach ($event in $events) { foreach ($kind in $kinds) {
        Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/sxfs_v3_vfs_host.dll').sxfs_vfs_contract($mode,$event,$kind); assert not n, f'VFS contract line {n}, mode $mode event $event kind $kind'")
        $checks+=@{mode=$mode;event=$event;kind=$kind;status='PASS'}
    } }
}
$cuts=22
Write-Host "PASS: VFS/adapter/grants, aliases/owners, stale vnodes, references, sizes, power exclusion, full volume/remount, $cuts poisoned write/flush cuts, mount claim lifetimes and protected devices."


$checks | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$script:Build/verification/phase8c/vfs-results.json" -Encoding UTF8
