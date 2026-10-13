param([switch]$Phase8A,[switch]$Phase8B,[switch]$Phase8C,[switch]$Phase8E,[switch]$Phase8F,[switch]$Phase8G,[switch]$Hardening)
if (($Phase8C -and ($Phase8A -or $Phase8B)) -or ($Phase8B -and $Phase8A)) { throw 'Select one SXFS format version.' }
if ($Phase8B -or $Phase8C) { $Phase8A=[switch]::new($true) }
. "$PSScriptRoot/Common.ps1"
$limine = Assert-Limine
$xorriso = Find-Tool 'xorriso.exe' 'SEYRIX_XORRISO'
if (!(Test-Path -LiteralPath "$script:Build/seyrix-kernel.elf")) { throw 'Build the kernel first: .\scripts\Build.ps1' }
if (!(Test-Path -LiteralPath "$script:Build/hello.elf")) { throw 'Build the independent userspace ELF first: .\scripts\Build.ps1' }
$stage = Join-Path $script:Build 'iso-root'
if ([IO.Path]::GetFullPath($stage) -ne [IO.Path]::GetFullPath((Join-Path $script:Root 'build/iso-root'))) {
    throw "Refusing to stage an ISO outside this project's build directory: $stage"
}
if (Test-Path -LiteralPath $stage) {
    $stageItem = Get-Item -LiteralPath $stage -Force
    if ($stageItem.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked ISO staging directory: $stage" }
    foreach ($child in Get-ChildItem -LiteralPath $stage -Force -Recurse) {
        if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing linked ISO staging path: $($child.FullName)" }
    }
    Remove-Item -LiteralPath $stage -Recurse -Force
}
New-Item -ItemType Directory -Force "$stage/boot/limine", "$stage/EFI/BOOT" | Out-Null
Copy-Item -LiteralPath "$script:Build/seyrix-kernel.elf" -Destination "$stage/boot/seyrix-kernel.elf"
& "$PSScriptRoot/New-Initramfs.ps1" -Phase8A:$Phase8A -Phase8E:$Phase8E -Phase8F:$Phase8F -Phase8G:$Phase8G -Hardening:$Hardening
Copy-Item -LiteralPath "$script:Build/initramfs.sxr" -Destination "$stage/boot/initramfs.sxr"
Copy-Item -LiteralPath "$script:Root/tools/limine.conf" -Destination "$stage/limine.conf"
foreach ($file in @('limine-bios.sys', 'limine-bios-cd.bin', 'limine-uefi-cd.bin')) {
    Copy-Item -LiteralPath "$limine/$file" -Destination "$stage/boot/limine/$file"
}
Copy-Item -LiteralPath "$limine/BOOTX64.EFI" -Destination "$stage/EFI/BOOT/BOOTX64.EFI"
Push-Location $script:Build
try {
Invoke-Tool $xorriso @('-as', 'mkisofs', '-R', '-r', '-J',
    '-b', 'boot/limine/limine-bios-cd.bin', '-no-emul-boot', '-boot-load-size', '4', '-boot-info-table',
    '--efi-boot', 'boot/limine/limine-uefi-cd.bin', '-efi-boot-part', '--efi-boot-image',
    '--protective-msdos-label', 'iso-root', '-o', 'seyrix.iso')
} finally { Pop-Location }
# The ISO now contains the staged files; keep no redundant copy in build/.
Remove-Item -LiteralPath $stage -Recurse -Force
# El Torito CD boot needs no BIOS hard-disk installation step.
Write-Host "Created $script:Build/seyrix.iso"
