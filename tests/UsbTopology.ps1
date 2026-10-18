. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$objects=@()
foreach ($source in @('kernel/drivers/usb/usb.c','kernel/drivers/usb/usb_storage.c','kernel/drivers/block.c','kernel/drivers/gpt.c','kernel/drivers/mbr.c','kernel/drivers/usb/xhci_ring.c','kernel/drivers/usb/hid_keyboard.c','kernel/core/string.c','tests/usb_host.c','tests/xhci_topology_host.c','tests/usb_storage_host.c')) {
    $object=Join-Path $script:Build ('usb_host_'+($source -replace '[/\\.]','_')+'.obj')
    Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-I',"$script:Root/kernel/include",'-c',"$script:Root/$source",'-o',$object)
    $objects+=$object
}
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/usb_host.dll")+$objects)
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/usb_host.py")

Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/usb_host.dll').validate_usb_writes(); assert not n, f'write rejection assertion line {n}'; print('PASS: strict read-only SCSI whitelist rejects writes, format, unmap and cache synchronization before transport.')")
$usbStorageObject=Join-Path $script:Build 'usb_host_kernel_drivers_usb_usb_storage_c.obj'
if (@($objects | Where-Object { $_ -eq $usbStorageObject }).Count -ne 1) { throw 'Expected exactly one ordinary USB storage object.' }
$diagnosticUsbStorageObject=Join-Path $script:Build 'usb_host_kernel_drivers_usb_usb_storage_readonly_diagnostic.obj'
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_USB_STORAGE_READONLY_DIAGNOSTIC=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/kernel/drivers/usb/usb_storage.c",'-o',$diagnosticUsbStorageObject)
$diagnosticObjects=@($objects | ForEach-Object { if ($_ -eq $usbStorageObject) { $diagnosticUsbStorageObject } else { $_ } })
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/usb_host_readonly_diagnostic.dll")+$diagnosticObjects)
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/usb_host_readonly_diagnostic.dll').validate_usb_writes(); assert not n, f'diagnostic write rejection assertion line {n}'; print('PASS: read-only diagnostic SCSI whitelist rejects writes, format, unmap and cache synchronization before transport.')")
$verifierUsbStorageObject=Join-Path $script:Build 'usb_host_kernel_drivers_usb_usb_storage_reboot_verifier.obj'
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_USB_STORAGE_REBOOT_VERIFIER=1','-I',"$PSScriptRoot/../kernel/include",'-c',"$PSScriptRoot/../kernel/drivers/usb/usb_storage.c",'-o',$verifierUsbStorageObject)
$verifierObjects=@($objects | ForEach-Object { if ($_ -eq $usbStorageObject) { $verifierUsbStorageObject } else { $_ } })
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/usb_host_readonly_reboot_verifier.dll")+$verifierObjects)
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/usb_host_readonly_reboot_verifier.dll').validate_usb_writes(); assert not n, f'verifier write rejection assertion line {n}'; print('PASS: reboot verifier BOT whitelist rejects write/flush/format/unmap/write-same/zone opcodes before transport.')")
$preflightUsbStorageObject=Join-Path $script:Build 'usb_host_kernel_drivers_usb_usb_storage_physical_preflight.obj'
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/kernel/drivers/usb/usb_storage.c",'-o',$preflightUsbStorageObject)
$preflightHostObject=Join-Path $script:Build 'usb_host_tests_usb_storage_host_physical_preflight.obj'
Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT=1','-I',"$script:Root/kernel/include",'-c',"$script:Root/tests/usb_storage_host.c",'-o',$preflightHostObject)
$preflightObjects=@($objects | ForEach-Object {
    if ($_ -eq $usbStorageObject) { $preflightUsbStorageObject }
    elseif ($_ -eq (Join-Path $script:Build 'usb_host_tests_usb_storage_host_c.obj')) { $preflightHostObject }
    else { $_ }
})
Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$script:Build/usb_host_physical_preflight.dll")+$preflightObjects)
Invoke-Tool $python @('-c',"import ctypes; n=ctypes.CDLL(r'$script:Build/usb_host_physical_preflight.dll').validate_usb_physical_preflight(); assert not n, f'physical preflight BOT allowlist assertion line {n}'; print('PASS: physical preflight admits only read-only BOT/SCSI commands, rejects media mutation before transport, bounds reads, and never invokes BOT reset recovery.')")
