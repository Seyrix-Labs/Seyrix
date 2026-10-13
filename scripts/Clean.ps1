param(
    [switch]$Full,
    [switch]$Apply
)
. "$PSScriptRoot/Common.ps1"

$projectRoot = [IO.Path]::GetFullPath($script:Root)
$buildRoot = [IO.Path]::GetFullPath($script:Build)
$expectedBuild = [IO.Path]::GetFullPath((Join-Path $projectRoot 'build'))
if (![string]::Equals($buildRoot, $expectedBuild, [StringComparison]::OrdinalIgnoreCase) -or
    !$buildRoot.StartsWith($projectRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing cleanup outside this project's build directory: $buildRoot"
}

function Get-DirectoryBytes {
    param([Parameter(Mandatory=$true)][string]$Path)
    if (!(Test-Path -LiteralPath $Path -PathType Container)) { return [int64]0 }
    $files = Get-ChildItem -LiteralPath $Path -File -Force -Recurse -ErrorAction Stop
    return [int64](($files | Measure-Object -Property Length -Sum).Sum)
}

function Assert-OrdinaryTarget {
    param([Parameter(Mandatory=$true)][string]$Path)
    if (!(Test-Path -LiteralPath $Path)) { return }
    $item = Get-Item -LiteralPath $Path -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing to clean a linked path: $($item.FullName)"
    }
    if ($item.PSIsContainer) {
        foreach ($child in Get-ChildItem -LiteralPath $Path -Force -Recurse -ErrorAction Stop) {
            if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Refusing to clean a linked path: $($child.FullName)"
            }
        }
    }
}

if (Test-Path -LiteralPath $buildRoot) {
    Assert-OrdinaryTarget $buildRoot
}

# Standard cleanup preserves verification artifacts, physical acceptance
# bundles, user disk images, logs, screenshots, and existing ISO/USB outputs.
# Full cleanup also targets only generated payloads in named historical snapshots.
$generatedExtensions = @('.o', '.obj', '.dll', '.lib')
if ($Full) { $generatedExtensions += @('.elf', '.map', '.sxr', '.bin') }
$targets = @()
if (Test-Path -LiteralPath $buildRoot -PathType Container) {
    $targets += @(Get-ChildItem -LiteralPath $buildRoot -File -Force |
        Where-Object { $_.Extension.ToLowerInvariant() -in $generatedExtensions })
    foreach ($relative in @('iso-root', '.tmp/build')) {
        $path = [IO.Path]::GetFullPath((Join-Path $buildRoot $relative))
        if (!$path.StartsWith($buildRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing cleanup outside the build directory: $path"
        }
        if (Test-Path -LiteralPath $path) { $targets += Get-Item -LiteralPath $path -Force }
    }

    if ($Full) {
        # These are historical snapshots copied by the named verification
        # runners. Keep their compact reports/logs and any physical evidence.
        # Remove only reproducible payload files from these exact roots.
        $verificationRoot = [IO.Path]::GetFullPath((Join-Path $buildRoot 'verification'))
        $historyRoots = @(
            'phase8f/prior-acceptance', 'phase8e/prior-acceptance',
            'phase8g/prior-host', 'phase8g/regressions',
            'phase8d-8f/prior-phase8c', 'phase8d-8e/prior-phase8c',
            'phase8d/prior-phase8c',
            'phase8h-preparation-20261012-175541-942',
            'phase8h-preparation-20261012-173751-153'
        )
        $historyExtensions = @('.img','.qcow2','.vhd','.vhdx','.iso','.fd','.efi','.bin','.ppm','.elf','.o','.obj','.map')
        $seen = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        foreach ($relative in $historyRoots) {
            $path = [IO.Path]::GetFullPath((Join-Path $verificationRoot $relative))
            if (!$path.StartsWith($verificationRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Refusing cleanup outside verification history: $path"
            }
            if (!(Test-Path -LiteralPath $path -PathType Container)) { continue }
            foreach ($file in Get-ChildItem -LiteralPath $path -File -Force -Recurse -ErrorAction Stop) {
                if ($file.FullName -match '(?i)(physical|hardware)') { continue }
                if ($file.Extension.ToLowerInvariant() -notin $historyExtensions) { continue }
                if (!($file.FullName.StartsWith($verificationRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase))) {
                    throw "Refusing cleanup outside verification: $($file.FullName)"
                }
                if ($seen.Add($file.FullName)) { $targets += $file }
            }
        }
    }
}

$before = Get-DirectoryBytes $buildRoot
$targetBytes = [int64](($targets | ForEach-Object {
    if ($_.PSIsContainer) { Get-DirectoryBytes $_.FullName } else { $_.Length }
} | Measure-Object -Sum).Sum)
if (!$targetBytes) { $targetBytes = 0 }
$driveRoot = [IO.Path]::GetPathRoot($projectRoot)
$drive = [IO.DriveInfo]::new($driveRoot)
Write-Host ("Build directory before: {0:N2} GiB" -f ($before / 1GB))
Write-Host ("Disk free before:       {0:N2} GiB ({1})" -f ($drive.AvailableFreeSpace / 1GB), $driveRoot)
Write-Host ("Approved cleanup size:  {0:N2} MiB across {1} item(s)" -f ($targetBytes / 1MB), $targets.Count)
foreach ($item in $targets) { Write-Host "$(if ($Apply) {'REMOVE'} else {'DRY-RUN remove'}): $($item.FullName)" }

if (!$Apply) {
    Write-Host 'Dry run complete; nothing was deleted. Use -Apply to review an explicit confirmation prompt.'
    return
}

$mode = if ($Full) { 'FULL' } else { 'STANDARD' }
$answer = Read-Host "Type CLEAN $mode to remove only the listed project build artifacts"
if ($answer -cne "CLEAN $mode") {
    Write-Host 'Cleanup cancelled; nothing was deleted.'
    return
}

foreach ($item in $targets) {
    Assert-OrdinaryTarget $item.FullName
    if ($item.PSIsContainer) {
        Remove-Item -LiteralPath $item.FullName -Recurse -Force
    } else {
        Remove-Item -LiteralPath $item.FullName -Force
    }
}

$after = Get-DirectoryBytes $buildRoot
$drive = [IO.DriveInfo]::new($driveRoot)
Write-Host ("Build directory after:  {0:N2} GiB" -f ($after / 1GB))
Write-Host ("Disk free after:        {0:N2} GiB ({1})" -f ($drive.AvailableFreeSpace / 1GB), $driveRoot)
Write-Host ("Build files removed:    {0:N2} MiB" -f (($before - $after) / 1MB))
