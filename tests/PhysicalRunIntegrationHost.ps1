. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools; $objects=@()
foreach ($source in @('kernel/core/string.c','kernel/drivers/block.c','kernel/drivers/ahci_model.c','kernel/drivers/physical_acceptance.c','kernel/drivers/physical_run.c','tests/physical_run_integration_host.c')) {
    $object=Join-Path $script:Build ('ahci_acceptance_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_4K_RUNBOUND=1','-DSEYRIX_4K_ENGINE_HOST_TEST=1','-DSEYRIX_PATRIOT_4K=1','-DSEYRIX_PHYSICAL_ACCEPTANCE=1','-DSEYRIX_STORAGE_IDENTITY=1','-DSEYRIX_AUTH_DIAGNOSTIC=1','-DSEYRIX_PARTITION_PREFLIGHT=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/physical_run_integration_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/physical_run_integration_host.py",'--library',"$script:Build/physical_run_integration_host.dll",'--out',"$script:Build/verification/physical-run-integration-host.json")
