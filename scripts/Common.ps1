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
