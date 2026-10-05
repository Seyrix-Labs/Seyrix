# Shared host-only image helper. Does not open devices or mount filesystems.
if (!('SeyrixUsbImage' -as [type])) {
    Add-Type -Path "$PSScriptRoot/UsbImage.cs"
}

function Get-UsbImageInputs {
    $limine = Assert-Limine
    if (!(Test-Path -LiteralPath "$script:Build/seyrix-kernel.elf" -PathType Leaf)) { throw 'Build the normal kernel first.' }
    return @{
        Efi = [IO.File]::ReadAllBytes("$limine/BOOTX64.EFI")
        Kernel = [IO.File]::ReadAllBytes("$script:Build/seyrix-kernel.elf")
        Config = [IO.File]::ReadAllBytes("$script:Root/tools/limine.conf")
    }
}
