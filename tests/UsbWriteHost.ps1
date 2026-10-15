. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$sources=@(
    'tests/usbwrite/usb_write_cdb.c',
    'tests/usbwrite/usb_write_cdb_selftest.c',
    'tests/usbwrite/usb_write_txn.c',
    'tests/usbwrite/usb_write_host.c'
)
$objects=@()
foreach ($source in $sources) {
    $object=Join-Path $script:Build ('usb_write_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$PSScriptRoot/usbwrite",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/usb_write_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/usbwrite/usb_write_host.py","$script:Build/usb_write_host.dll")

# The kernel-linked USB BOT implementation remains the production read-only
# path. Its host harness attempts each prohibited CDB and asserts that no bulk
# callback was invoked.
& "$PSScriptRoot/UsbTopology.ps1"
if (!$?) { throw 'Production/read-only USB whitelist regression failed.' }
