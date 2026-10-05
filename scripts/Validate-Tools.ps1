param([ValidateSet('Kernel', 'Image', 'Run', 'UsbImage', 'Uefi', 'All')][string]$Stage = 'All')
. "$PSScriptRoot/Common.ps1"
$tools = Get-KernelTools
Invoke-Tool $tools.Clang @('--version')
Invoke-Tool $tools.Lld @('--version')
if ($Stage -in @('Image', 'All')) {
    $xorriso = Find-Tool 'xorriso.exe' 'SEYRIX_XORRISO'
    Invoke-Tool $xorriso @('-version')
    $null = Assert-Limine
}
if ($Stage -in @('Run', 'All')) {
    Invoke-Tool (Get-Qemu) @('--version')
}
if ($Stage -in @('UsbImage', 'All')) {
    $null = Assert-Limine
    . "$PSScriptRoot/UsbImage.ps1"
    Write-Host 'USB image generator: built-in PowerShell Add-Type/.NET (no external tool).'
}
if ($Stage -eq 'Uefi') {
    Invoke-Tool (Get-Qemu) @('--version')
    $firmware = Get-UefiFirmware
    Write-Host "UEFI code: $($firmware.Code); variables template: $($firmware.Vars)"
}
Write-Host "Dependency validation passed: $Stage"
