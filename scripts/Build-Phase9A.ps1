param([ValidateSet('Error','Warn','Info','Debug','Trace')][string]$LogLevel='Info')
. "$PSScriptRoot/Common.ps1"

# The normal build remains the default boot image. This explicit profile adds
# the compositor and native clients to the canonical ISO and initramfs paths.
& "$PSScriptRoot/Build.ps1" -LogLevel $LogLevel
$apps=@(
    @{Name='graphicsdemo';Source='userland/apps/graphicsdemo/main.c'},
    @{Name='ipcserver';Source='userland/apps/ipcserver/main.c'},
    @{Name='ipcclient';Source='userland/apps/ipcclient/main.c'},
    @{Name='aerocomp';Source='userland/apps/aerocomp/main.c'},
    @{Name='aero-one';Source='userland/apps/aero/one.c'},
    @{Name='aero-two';Source='userland/apps/aero/two.c'},
    @{Name='aero-cpp-test';Source='userland/apps/aero/cpp-test.cpp';AeroUi=$false},
    @{Name='aero-ui-demo';Source='userland/apps/aero-ui-demo/main.cpp';AeroUi=$true}
)
foreach($app in $apps) {
    $buildArgs=@{Source=(Join-Path $script:Root $app.Source);Output=(Join-Path $script:Build "$($app.Name).elf")}
    if($app.ContainsKey('AeroUi') -and $app['AeroUi']) { $buildArgs.AeroUi=$true }
    & "$PSScriptRoot/Build-App.ps1" @buildArgs
}
& "$PSScriptRoot/New-Image.ps1" -Phase9A
$identity=Write-Phase9ABuildIdentity -LogLevel $LogLevel
Write-Host "Built the Aero demonstration image at $(Join-Path $script:Build 'seyrix.iso')."
Write-Host "ISO SHA-256: $($identity.artifacts.iso.sha256)"
