Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$script:Root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$script:Build = Join-Path $script:Root 'build'
$script:HiddenWindow = if ($IsWindows) { @{WindowStyle='Hidden'} } else { @{} }
$script:LimineCommit = '7a9013f305de0bea1f6310e76e7baba30499fef0'

function Invoke-Tool {
    param([string]$Executable, [string[]]$Arguments)
    if (!$IsWindows -and $Arguments -contains '--target=x86_64-pc-windows-msvc') {
        $Arguments = @($Arguments | Where-Object { $_ -notin @('--target=x86_64-pc-windows-msvc','-mno-stack-arg-probe') })
        $Arguments += @('-fPIC','-D__declspec(x)=')
    } elseif (!$IsWindows -and $Arguments -contains '/dll') {
        $output = @($Arguments | Where-Object { $_ -like '/out:*' })
        if ($output.Count -ne 1) { throw 'Expected one host library output.' }
        $objects = @($Arguments | Where-Object { $_ -notmatch '^/' -and $_ -notin @('-flavor','link') })
        # Absolute source/object paths also begin with / on POSIX.
        $objects += @($Arguments | Where-Object { $_ -match '\.(obj|o)$' })
        $Arguments = @('-shared','-Bsymbolic','--no-undefined','--gc-sections','-o',$output[0].Substring(5)) + @($objects | Select-Object -Unique)
    }
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Tool failed (exit $LASTEXITCODE): $Executable"
    }
}

function Find-Tool {
    param([string]$Name, [string]$Override, [string]$Fallback = '')
    $value = [Environment]::GetEnvironmentVariable($Override)
    if ($value) {
        if (!(Test-Path -LiteralPath $value -PathType Leaf)) {
            throw "$Override points to a missing executable: $value"
        }
        return [IO.Path]::GetFullPath($value)
    }
    $command = Get-Command $Name -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { return $command.Source }
    if ($Fallback -and (Test-Path -LiteralPath $Fallback -PathType Leaf)) { return $Fallback }
    throw "Missing $Name. Install it and add it to PATH, or set $Override to its executable path. See docs/build.md."
}

function Get-KernelTools {
    return @{
        Clang = Find-Tool 'clang.exe' 'SEYRIX_CLANG'
        Lld = Find-Tool 'ld.lld.exe' 'SEYRIX_LLD'
    }
}

function Get-Qemu {
    return Find-Tool 'qemu-system-x86_64.exe' 'SEYRIX_QEMU' (Join-Path $env:ProgramFiles 'qemu/qemu-system-x86_64.exe')
}

function Assert-Limine {
    $directory = Join-Path $script:Root 'tools/limine'
    $git = Find-Tool 'git.exe' 'SEYRIX_GIT'
    if (!(Test-Path -LiteralPath "$directory/limine-bios-cd.bin")) {
        throw 'Limine is missing. Run: .\scripts\Fetch-Limine.ps1'
    }
    $commit = & $git -C $directory rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $commit -ne $script:LimineCommit) {
        throw 'Limine revision differs from the pinned boot dependency. Use a clean checkout from Fetch-Limine.ps1.'
    }
    $status = & $git -C $directory status --porcelain --untracked-files=no
    if ($LASTEXITCODE -ne 0 -or $status) { throw 'Limine checkout has modified tracked files.' }
    foreach ($file in @('limine-bios.sys', 'limine-bios-cd.bin', 'limine-uefi-cd.bin', 'BOOTX64.EFI')) {
        if (!(Test-Path -LiteralPath "$directory/$file" -PathType Leaf)) { throw "Missing Limine file: $file" }
    }
    return $directory
}

function Get-UefiFirmware {
    $share = Join-Path (Split-Path (Get-Qemu)) 'share'
    $code = $env:SEYRIX_UEFI_CODE
    $vars = $env:SEYRIX_UEFI_VARS
    if (!$code) { $code = Join-Path $share 'edk2-x86_64-code.fd' }
    if (!$vars) { $vars = Join-Path $share 'edk2-i386-vars.fd' }
    foreach ($path in @($code, $vars)) {
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
            throw "Missing UEFI firmware: $path. Set SEYRIX_UEFI_CODE and SEYRIX_UEFI_VARS to a matching x86-64 EDK2 code/variables pair."
        }
    }
    return @{ Code = [IO.Path]::GetFullPath($code); Vars = [IO.Path]::GetFullPath($vars) }
}

function Get-Phase9BuildSourceFingerprint {
    $records = [Collections.Generic.List[string]]::new()
    foreach ($scope in @('kernel','userland','scripts')) {
        $scopeRoot = Join-Path $script:Root $scope
        if (!(Test-Path -LiteralPath $scopeRoot -PathType Container)) {
            throw "Missing Phase 9 build source directory: $scopeRoot"
        }
        foreach ($file in Get-ChildItem -LiteralPath $scopeRoot -File -Recurse -Force) {
            if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            $relative = $file.FullName.Substring($script:Root.Length + 1).Replace('\','/')
            $sha256 = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
            $records.Add("$relative=$sha256")
        }
    }
    $limineConfig = Join-Path $script:Root 'tools/limine.conf'
    if (!(Test-Path -LiteralPath $limineConfig -PathType Leaf)) { throw "Missing Limine configuration: $limineConfig" }
    $limineConfigHash = (Get-FileHash -LiteralPath $limineConfig -Algorithm SHA256).Hash.ToLowerInvariant()
    $records.Add("tools/limine.conf=$limineConfigHash")
    $records.Add("limine-commit=$script:LimineCommit")
    $canonical = [Text.Encoding]::UTF8.GetBytes([string]::Join("`n", @($records | Sort-Object -CaseSensitive)))
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        return ([BitConverter]::ToString($hasher.ComputeHash($canonical))).Replace('-','').ToLowerInvariant()
    } finally { $hasher.Dispose() }
}

function Get-Phase9BuildArtifactHashes {
    $files = [ordered]@{
        iso = 'seyrix.iso'
        kernel = 'seyrix-kernel.elf'
        initramfs = 'initramfs.sxr'
        aerocomp = 'aerocomp.elf'
        aeroUiDemo = 'aero-ui-demo.elf'
    }
    $artifacts = [ordered]@{}
    foreach ($name in $files.Keys) {
        $relative = [string]$files[$name]
        $path = Join-Path $script:Build $relative
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing Phase 9 build artifact: $path" }
        $artifacts[$name] = [ordered]@{
            path = $relative
            sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    }
    return $artifacts
}

function Get-Phase9BuildIdentityId {
    param(
        [string]$Profile,
        [string]$LogLevel,
        [string]$SourceRevision,
        [string]$SourceFingerprint,
        [string]$LimineRevision,
        [System.Collections.IDictionary]$Artifacts
    )
    $parts = [Collections.Generic.List[string]]::new()
    foreach ($value in @('schema=1',"profile=$Profile","log-level=$LogLevel",("source-revision=$SourceRevision"),("source-fingerprint=$SourceFingerprint"),("limine-commit=$LimineRevision"))) {
        $parts.Add($value)
    }
    foreach ($name in @('iso','kernel','initramfs','aerocomp','aeroUiDemo')) {
        $parts.Add("artifact:$name=$($Artifacts[$name].sha256)")
    }
    $bytes = [Text.Encoding]::UTF8.GetBytes([string]::Join("`n",$parts))
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        return ([BitConverter]::ToString($hasher.ComputeHash($bytes))).Replace('-','').ToLowerInvariant()
    } finally { $hasher.Dispose() }
}

function Write-Phase9ABuildIdentity {
    param([ValidateSet('Error','Warn','Info','Debug','Trace')][string]$LogLevel)
    $git = Find-Tool 'git.exe' 'SEYRIX_GIT'
    $revision = & $git -C $script:Root rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Could not read the source revision for the Phase 9 build identity.' }
    $revision = ([string]$revision).Trim().ToLowerInvariant()
    $fingerprint = Get-Phase9BuildSourceFingerprint
    $artifacts = Get-Phase9BuildArtifactHashes
    $manifest = [ordered]@{
        schemaVersion = 1
        profile = 'Phase9A'
        logLevel = $LogLevel
        sourceRevision = $revision
        sourceFingerprint = $fingerprint
        limineCommit = $script:LimineCommit
        artifacts = $artifacts
    }
    $manifest.buildId = Get-Phase9BuildIdentityId -Profile $manifest.profile -LogLevel $manifest.logLevel -SourceRevision $manifest.sourceRevision -SourceFingerprint $manifest.sourceFingerprint -LimineRevision $manifest.limineCommit -Artifacts $manifest.artifacts
    $manifestPath = Join-Path $script:Build 'seyrix.iso.build.json'
    $manifestToken = [Guid]::NewGuid().ToString('N')
    $temporaryPath = "$manifestPath.$manifestToken.tmp"
    $backupPath = "$manifestPath.$manifestToken.bak"
    try {
        $json = $manifest | ConvertTo-Json -Depth 8
        [IO.File]::WriteAllText($temporaryPath,$json,[Text.UTF8Encoding]::new($false))
        if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
            [IO.File]::Replace($temporaryPath,$manifestPath,$backupPath,$true)
            if (Test-Path -LiteralPath $backupPath -PathType Leaf) {
                Remove-Item -LiteralPath $backupPath -Force
            }
        } else {
            [IO.File]::Move($temporaryPath,$manifestPath)
        }
    } finally {
        if (Test-Path -LiteralPath $temporaryPath -PathType Leaf) { Remove-Item -LiteralPath $temporaryPath -Force }
    }
    Write-Host ("Build identity: {0} (source {1}; log level {2})" -f $manifest.buildId,$manifest.sourceRevision,$manifest.logLevel)
    return $manifest
}

function Assert-Phase9ABuildIdentity {
    param([ValidateSet('Info')][string]$RequiredLogLevel='Info')
    $manifestPath = Join-Path $script:Build 'seyrix.iso.build.json'
    if (!(Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "The Aero ISO has no build identity manifest. Run .\scripts\Build-Phase9A.ps1 -LogLevel $RequiredLogLevel first."
    }
    try {
        $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    } catch {
        throw "The Aero ISO build identity manifest is unreadable. Rebuild with .\scripts\Build-Phase9A.ps1 -LogLevel $RequiredLogLevel."
    }
    if ($manifest.schemaVersion -ne 1 -or $manifest.profile -cne 'Phase9A') { throw 'The Aero ISO build identity has an unsupported schema or profile.' }
    if ($manifest.logLevel -cne $RequiredLogLevel) {
        throw "The Aero ISO uses log level '$($manifest.logLevel)'; the interactive launcher requires '$RequiredLogLevel'. Rebuild with .\scripts\Build-Phase9A.ps1 -LogLevel $RequiredLogLevel."
    }
    if ($manifest.limineCommit -cne $script:LimineCommit) { throw 'The Aero ISO build identity uses a different Limine revision.' }
    if ($manifest.sourceRevision -cnotmatch '^[0-9a-f]{40,64}$' -or $manifest.sourceFingerprint -cnotmatch '^[0-9a-f]{64}$') { throw 'The Aero ISO build identity contains malformed source identifiers.' }
    $currentFingerprint = Get-Phase9BuildSourceFingerprint
    if ($manifest.sourceFingerprint -cne $currentFingerprint) {
        throw "The Aero ISO was built from different kernel, userland, or build-script contents. Rebuild with .\scripts\Build-Phase9A.ps1 -LogLevel $RequiredLogLevel."
    }
    $expectedArtifacts = [ordered]@{
        iso = 'seyrix.iso'
        kernel = 'seyrix-kernel.elf'
        initramfs = 'initramfs.sxr'
        aerocomp = 'aerocomp.elf'
        aeroUiDemo = 'aero-ui-demo.elf'
    }
    $artifacts = [ordered]@{}
    foreach ($name in $expectedArtifacts.Keys) {
        $relative = [string]$expectedArtifacts[$name]
        $entry = $manifest.artifacts.PSObject.Properties[$name].Value
        if (!$entry -or $entry.path -cne $relative -or $entry.sha256 -cnotmatch '^[0-9a-f]{64}$') {
            throw "The Aero ISO build identity is missing or malformed for artifact '$name'."
        }
        $path = Join-Path $script:Build $relative
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "The identified Aero artifact is missing: $path" }
        $actualHash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($entry.sha256 -cne $actualHash) { throw "Aero artifact '$relative' no longer matches its build identity. Rebuild with .\scripts\Build-Phase9A.ps1 -LogLevel $RequiredLogLevel." }
        $artifacts[$name] = [ordered]@{path=$relative;sha256=$actualHash}
    }
    $expectedId = Get-Phase9BuildIdentityId -Profile $manifest.profile -LogLevel $manifest.logLevel -SourceRevision $manifest.sourceRevision -SourceFingerprint $manifest.sourceFingerprint -LimineRevision $manifest.limineCommit -Artifacts $artifacts
    if ($manifest.buildId -cne $expectedId) { throw 'The Aero ISO build identity checksum is invalid.' }
    return $manifest
}
