param(
    [switch]$DryRun,
    [switch]$IncludeAcceptanceEvidence
)
. "$PSScriptRoot/Common.ps1"

$canonicalAcceptance = 'physical-phase7d-acceptance-20261010-120609'
$approvedRoot = [IO.Path]::GetFullPath($script:Root)
$approvedBuild = [IO.Path]::GetFullPath($script:Build)
$expectedBuild = [IO.Path]::GetFullPath((Join-Path $approvedRoot 'build'))
if ($approvedBuild -ne $expectedBuild -or !$approvedBuild.StartsWith($approvedRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Refusing cleanup outside the workspace build directory.'
}

function Assert-OrdinaryPath {
    param([Parameter(Mandatory=$true)][string]$Path)
    if (!(Test-Path -LiteralPath $Path)) { return }
    $item = Get-Item -LiteralPath $Path -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing to clean linked path: $($item.FullName)"
    }
}

function Remove-ApprovedItem {
    param([Parameter(Mandatory=$true)][string]$Path)
    $full = [IO.Path]::GetFullPath($Path)
    $insideBuild = $full.StartsWith($approvedBuild + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)
    $rootGenerated = (Split-Path -Parent $full) -eq $approvedRoot -and ([IO.Path]::GetExtension($full) -in @('.log','.tmp','.temp','.dmp'))
    $cacheGenerated = $full.StartsWith((Join-Path $approvedRoot 'tests') + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -or
        $full.StartsWith((Join-Path $approvedRoot 'kernel') + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)
    if (!$insideBuild -and !$rootGenerated -and !$cacheGenerated) { throw "Path is not an approved generated output: $full" }
    Assert-OrdinaryPath $full
    if ($DryRun) { Write-Host "DRY-RUN remove: $full"; return }
    Remove-Item -LiteralPath $full -Recurse -Force
    Write-Host "Removed: $full"
}

Assert-OrdinaryPath $approvedBuild
if (Test-Path -LiteralPath $approvedBuild) {
    foreach ($item in Get-ChildItem -LiteralPath $approvedBuild -Force) {
        if (!$IncludeAcceptanceEvidence -and $item.Name -eq $canonicalAcceptance) {
            Write-Host "Preserved canonical Phase 7D evidence: $($item.FullName)"
            continue
        }
        Remove-ApprovedItem $item.FullName
    }
}

Get-ChildItem -LiteralPath $approvedRoot -File -Force | Where-Object { $_.Extension -in @('.log','.tmp','.temp','.dmp') } |
    ForEach-Object { Remove-ApprovedItem $_.FullName }
foreach ($cache in @(
    (Join-Path $approvedRoot 'tests/__pycache__'),
    (Join-Path $approvedRoot 'kernel/arch/x86_64/.idea'),
    (Join-Path $approvedRoot 'kernel/drivers/.idea')
)) {
    if (Test-Path -LiteralPath $cache) { Remove-ApprovedItem $cache }
}

if ($IncludeAcceptanceEvidence) {
    Write-Warning 'The canonical Phase 7D evidence was included because -IncludeAcceptanceEvidence was explicitly supplied.'
}
Write-Host $(if ($DryRun) {'Dry run complete; nothing was deleted.'} else {'Generated-output cleanup complete.'})
