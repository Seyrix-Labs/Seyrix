. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$objects=@()
foreach ($source in @('kernel/drivers/pci.c','kernel/drivers/pci_irq.c','kernel/core/string.c','tests/pci_host.c')) {
    $object=Join-Path $script:Build ('pci_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/pci_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/pci_host.py")
$mappingObjects=@()
foreach ($source in @('kernel/drivers/pci_mapping.c','kernel/core/string.c','tests/pci_mapping_host.c')) {
    $object=Join-Path $script:Build ('pci_mapping_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $mappingObjects+=$object
}
$mappingDll=Join-Path $script:Build 'pci_mapping_host.dll'
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$mappingDll")+$mappingObjects)
Invoke-Tool $python @("$PSScriptRoot/pci_mapping_host.py",$mappingDll)
