. "$PSScriptRoot/Common.ps1"
$git = Find-Tool 'git.exe' 'SEYRIX_GIT'
$destination = Join-Path $script:Root 'tools/limine'
if (Test-Path -LiteralPath $destination) {
    $null = Assert-Limine
    Write-Host 'Pinned Limine already present.'
    return
}
Invoke-Tool $git @('clone', '--depth', '1', '--branch', 'v10.0.0-binary',
    'https://github.com/limine-bootloader/limine.git', $destination)
$null = Assert-Limine
Write-Host "Fetched Limine v10.0.0 at $script:LimineCommit"
