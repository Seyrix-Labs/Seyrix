param()
. "$PSScriptRoot/Common.ps1"

# The normal build remains the default boot image. This explicit profile adds
# the compositor and its two clients to the canonical ISO and initramfs paths.
& "$PSScriptRoot/Build.ps1"
$apps=@(
    @{Name='graphicsdemo';Source='userland/apps/graphicsdemo/main.c'},
    @{Name='ipcserver';Source='userland/apps/ipcserver/main.c'},
    @{Name='ipcclient';Source='userland/apps/ipcclient/main.c'},
    @{Name='aerocomp';Source='userland/apps/aerocomp/main.c'},
    @{Name='aero-one';Source='userland/apps/aero/one.c'},
    @{Name='aero-two';Source='userland/apps/aero/two.c'},
    @{Name='aero-cpp-test';Source='userland/apps/aero/cpp-test.cpp'}
)
foreach($app in $apps) {
    & "$PSScriptRoot/Build-App.ps1" -Source (Join-Path $script:Root $app.Source) -Output (Join-Path $script:Build "$($app.Name).elf")
}
& "$PSScriptRoot/New-Image.ps1" -Phase9A
Write-Host "Built the Aero demonstration image at $(Join-Path $script:Build 'seyrix.iso')."
