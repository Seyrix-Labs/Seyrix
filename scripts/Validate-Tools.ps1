param([ValidateSet('Kernel', 'Image', 'Run', 'All')][string]$Stage = 'All')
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
Write-Host "Dependency validation passed: $Stage"
