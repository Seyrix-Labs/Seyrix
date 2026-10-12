# Independent preparation only. This runner never starts or replaces a security
# scan and cannot mark Phase 8H COMPLETE, even when all baseline tests pass.
param([switch]$QemuBaseline, [switch]$StorageBaseline)
. "$PSScriptRoot/../scripts/Common.ps1"
if ($QemuBaseline -and $StorageBaseline) { throw 'Select one baseline mode per isolated run.' }

$origin = $script:Root
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$evidence = Join-Path $script:Build "verification/phase8h-preparation-$stamp"
$copy = Join-Path $evidence 'workspace'
if (Test-Path -LiteralPath $evidence) { throw 'Evidence directory already exists.' }
# Resolve and reject links before creating any evidence or test output.
$ancestor = Get-Item -LiteralPath $origin
while ($null -ne $ancestor) {
    if ($ancestor.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked workspace ancestry is not supported.' }
    $ancestor = $ancestor.Parent
}
foreach ($path in @($script:Build, "$script:Build/verification")) {
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Linked evidence ancestor: $path"
    }
}
$inputs = @(git -C $origin ls-files --cached --others --exclude-standard | Sort-Object -Unique)
if ($LASTEXITCODE -ne 0) { throw 'Cannot inventory source inputs.' }
$oldFiles = @(Get-ChildItem -LiteralPath $script:Build -File -Recurse -Force)
if (@($oldFiles | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count) {
    throw 'Linked build files are not supported.'
}
New-Item -ItemType Directory -Path $copy | Out-Null
$state = [ordered]@{
    phase8hStatus='PENDING'; deepSecurityScan='BLOCKED'; baselineStatus='RUNNING'
    scope='Existing baseline tests only; no security scan or new kernel audit'
    qemuRequested=($QemuBaseline.IsPresent -or $StorageBaseline.IsPresent)
    storageRequested=$StorageBaseline.IsPresent; physicalStorageTouched=$false
    sourceRoot=$origin; workspace=$copy; startedUtc=[DateTime]::UtcNow.ToString('o')
    steps=@(); preservation='PENDING'
}
$prior = @()
$historyCaptured = $false
function Save-State { $state | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath "$evidence/preparation-summary.json" }
function Invoke-BaselineStep {
    param([string]$Name, [string]$RelativeScript, [string[]]$ScriptArguments=@())
    $timer = [Diagnostics.Stopwatch]::StartNew()
    & $toolPaths.PowerShell -NoProfile -File (Join-Path $copy $RelativeScript) @ScriptArguments *> "$evidence/$Name.log"
    $code = $LASTEXITCODE
    $state.steps += [ordered]@{name=$Name; script=$RelativeScript; arguments=$ScriptArguments; exitCode=$code; elapsedSeconds=[Math]::Round($timer.Elapsed.TotalSeconds,3)}
    Save-State
    if ($code -ne 0) { throw "Baseline step failed: $Name (exit $code). See $evidence/$Name.log" }
    Write-Host "PASS: $Name"
}
function Save-BaselineImage {
    param([string]$Name)
    $destination = "$copy/build/verification/phase8h-storage-artifacts/$Name"
    if (Test-Path -LiteralPath $destination) { throw 'Image snapshot already exists.' }
    New-Item -ItemType Directory -Path $destination | Out-Null
    foreach ($name in @('seyrix-kernel.elf','seyrix.iso','initramfs.sxr','kernel.map')) {
        Copy-Item -LiteralPath "$copy/build/$name" -Destination $destination
    }
}
Save-State
try {
    # Metadata covers every previous build file. Hashes additionally cover logs,
    # JSON, reports and manifests; large historical binaries are never opened for writing.
    $prior = @($oldFiles | ForEach-Object {
        [ordered]@{path=$_.FullName; bytes=$_.Length; modifiedUtc=$_.LastWriteTimeUtc.ToString('o');
            sha256=$(if ($_.Extension -in @('.json','.log','.txt','.md','.csv','.ps1','.py')) {(Get-FileHash -LiteralPath $_.FullName).Hash} else {$null})}
    })
    $prior | ConvertTo-Json -Depth 4 | Set-Content "$evidence/historical-before.json"
    $historyCaptured = $true
    git -C $origin status --porcelain=v2 --branch --untracked-files=all | Set-Content "$evidence/git-status-before.txt"
    git -C $origin rev-parse HEAD | Set-Content "$evidence/head.txt"
    $manifest = @(foreach ($relative in $inputs) {
        $source = Join-Path $origin $relative
        $item = Get-Item -LiteralPath $source
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked source: $relative" }
        $destination = Join-Path $copy $relative
        New-Item -ItemType Directory -Force (Split-Path $destination) | Out-Null
        Copy-Item -LiteralPath $source -Destination $destination
        $hash = (Get-FileHash -LiteralPath $source).Hash
        if ($hash -ne (Get-FileHash -LiteralPath $destination).Hash) { throw "Copy mismatch: $relative" }
        [ordered]@{path=$relative; sha256=$hash}
    })
    $manifest | ConvertTo-Json -Depth 4 | Set-Content "$evidence/source-sha256.json"
    New-Item -ItemType Directory "$copy/build" | Out-Null
    $toolPaths = Get-KernelTools
    $toolPaths.Git = Find-Tool 'git.exe' 'SEYRIX_GIT'
    $toolPaths.PowerShell = (Get-Process -Id $PID).Path
    $toolPaths.Python = if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
    $toolPaths.Qemu = Get-Qemu
    $toolPaths.Xorriso = Find-Tool 'xorriso.exe' 'SEYRIX_XORRISO'
    $inventory = @(foreach ($name in ($toolPaths.Keys | Sort-Object)) {
        $exe = $toolPaths[$name]
        [string[]]$versionArguments = if ($name -eq 'Xorriso') {@('-version')} else {@('--version')}
        $version = (& $exe @versionArguments 2>&1 | Out-String).Trim()
        $versionExit = $LASTEXITCODE
        $version | Set-Content "$evidence/tool-$name-version.txt"
        if ($versionExit -ne 0) { throw "Cannot read $name version (exit $versionExit)." }
        [ordered]@{name=$name; path=$exe; sha256=(Get-FileHash -LiteralPath $exe).Hash; version=$version}
    })
    $limine = Assert-Limine
    if (@(Get-ChildItem -LiteralPath $limine -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint }).Count) {
        throw 'Linked Limine files are not supported.'
    }
    foreach ($name in @('limine.exe','limine-bios.sys','limine-bios-cd.bin','limine-uefi-cd.bin','BOOTX64.EFI')) {
        $inventory += [ordered]@{name=$name; path="$limine/$name"; sha256=(Get-FileHash -LiteralPath "$limine/$name").Hash; version="Limine commit $script:LimineCommit"}
    }
    $inventory | ConvertTo-Json -Depth 4 | Set-Content "$evidence/toolchain-sha256.json"
    [ordered]@{os=[Runtime.InteropServices.RuntimeInformation]::OSDescription; runtime=[Runtime.InteropServices.RuntimeInformation]::FrameworkDescription; processArchitecture=[Runtime.InteropServices.RuntimeInformation]::ProcessArchitecture.ToString(); powershell=$PSVersionTable.PSVersion.ToString(); timezone='Europe/Budapest'; testCpuCount=1; testAcceleration='tcg'; testMachine='q35'} |
        ConvertTo-Json | Set-Content "$evidence/environment.json"
    # Copy the pinned dependency including its Git metadata for Assert-Limine.
    # Never reuse the original build directory or link output directories.
    Copy-Item -LiteralPath $limine -Destination "$copy/tools/limine" -Recurse
    if (!$StorageBaseline) {
        foreach ($name in @('Acpi','Pci','Routing','DmaHost','StorageHost','AhciHost','NvmeHost','VirtioHost','SerialBootHost')) {
            Invoke-BaselineStep $name "tests/$name.ps1"
        }
    }
    if ($StorageBaseline) {
        # Unchanged historical guests. Every disk path is generated beneath the
        # isolated build tree. No raw disks, passthrough, UEFI or 512 MiB suites.
        Invoke-BaselineStep 'Build-NVMe-read' 'scripts/Build.ps1' @('-Phase7A','-BootCheckpoint','0')
        Invoke-BaselineStep 'Image-NVMe-read' 'scripts/New-Image.ps1'
        Save-BaselineImage 'nvme-read'
        Invoke-BaselineStep 'NVMe-512-read' 'tests/StorageQemu.ps1'
        Invoke-BaselineStep 'NVMe-4096-multi-read' 'tests/StorageQemu.ps1' @('-Sector','4096','-DualController','-MultipleNamespaces')
        Invoke-BaselineStep 'Build-AHCI-read' 'scripts/Build.ps1' @('-Phase7C1','-BootCheckpoint','0')
        Invoke-BaselineStep 'Image-AHCI-read' 'scripts/New-Image.ps1'
        Save-BaselineImage 'ahci-read'
        Invoke-BaselineStep 'AHCI-multi-read' 'tests/AhciStorageQemu.ps1' @('-MultipleDisks')
        Invoke-BaselineStep 'Build-SXFS-v3' 'scripts/Build.ps1' @('-Phase8C','-BootCheckpoint','0')
        Invoke-BaselineStep 'Image-SXFS-v3' 'scripts/New-Image.ps1' @('-Phase8C')
        Invoke-BaselineStep 'SXFS-v3-persistence' 'tests/Phase8CQemu.ps1'
        Invoke-BaselineStep 'SXFS-v3-live-cuts' 'tests/Phase8CLiveQemu.ps1'
        Invoke-BaselineStep 'Build-ordinary' 'scripts/Build.ps1'
        Invoke-BaselineStep 'Image-ordinary' 'scripts/New-Image.ps1'
        Invoke-BaselineStep 'Inspect-ordinary-ELF' 'tests/Inspect-Elf.ps1'
        Invoke-BaselineStep 'Inspect-ordinary-initramfs' 'tests/Inspect-Initramfs.ps1'
        Save-BaselineImage 'ordinary'
        $ordinaryMap = Get-Content "$copy/build/kernel.map" -Raw
        if ($ordinaryMap -match '\b(ipc_lifecycle_test|ipc_test_boot_receive|force_owner|sx_exec|sx_init|sxfs_prepare|block_write_owned|sxfs_commit_observe)\b') {
            throw 'Existing fixture/writer exclusion check failed for ordinary image.'
        }
        Invoke-BaselineStep 'SXFS-ordinary-protection' 'tests/Phase8CQemu.ps1' @('-Production')
    } elseif ($QemuBaseline) {
        Invoke-BaselineStep 'Phase8G-existing-full' 'tests/Phase8G.ps1' @('-Qemu','-EvidenceName','phase8g-8hbaseline')
    } else {
        Invoke-BaselineStep 'Build-nativehello' 'scripts/Build-App.ps1' @('-Source',"$copy/userland/apps/nativehello/main.c")
        foreach ($name in @('Phase8GHost','Phase8EHost','Phase8FHost','Phase8FOptimizationHost','PhysicalOwnershipFence','PhysicalBlockHost','Fat32Host','SxfsV3Host','SxfsV3VfsHost','PowerSyncHost')) {
            Invoke-BaselineStep $name "tests/$name.ps1"
        }
    }
    $state.baselineStatus = if ($StorageBaseline) {'EXISTING_STORAGE_BASELINE_PASS'} elseif ($QemuBaseline) {'EXISTING_QEMU_BASELINE_PASS'} else {'EXISTING_HOST_BASELINE_PASS'}
} catch {
    $state.baselineStatus='FAIL'
    $state.error=$_.Exception.Message
    throw
} finally {
    try {
        $changes = @(foreach ($item in $prior) {
            if (!(Test-Path -LiteralPath $item.path -PathType Leaf)) { $item.path; continue }
            $now = Get-Item -LiteralPath $item.path
            if ($now.Length -ne $item.bytes -or $now.LastWriteTimeUtc.ToString('o') -ne $item.modifiedUtc) { $item.path; continue }
            if ($item.sha256 -and (Get-FileHash -LiteralPath $item.path).Hash -ne $item.sha256) { $item.path }
        })
        $state.preservation = if (!$historyCaptured) {'INCOMPLETE'} elseif ($changes.Count) {'FAIL'} else {'PASS'}
        [ordered]@{status=$state.preservation; filesChecked=$prior.Count; contentHashesChecked=@($prior | Where-Object {$_.sha256}).Count; changedPaths=$changes} |
            ConvertTo-Json -Depth 4 | Set-Content "$evidence/historical-after.json"
        if ($changes.Count) { $state.baselineStatus='FAIL'; throw 'Historical files changed. Do not automatically restore concurrent user work.' }
    } finally {
        Get-ChildItem -LiteralPath "$copy/build" -Recurse -File -ErrorAction SilentlyContinue |
            Where-Object {$_.Extension -in @('.elf','.iso','.sxr','.dll')} |
            ForEach-Object {[ordered]@{path=$_.FullName.Substring($copy.Length+1);sha256=(Get-FileHash -LiteralPath $_.FullName).Hash}} |
            ConvertTo-Json -Depth 4 | Set-Content "$evidence/artifact-sha256.json"
        $state.finishedUtc=[DateTime]::UtcNow.ToString('o')
        Save-State
        Write-Host "Phase 8H PENDING; Deep Security Scan BLOCKED. Evidence: $evidence"
    }
}
