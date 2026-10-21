param([ValidateSet('tcg','whpx')][string]$Accel='tcg')
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/Common.ps1"

$iso = Join-Path $script:Build 'seyrix.iso'
if (!(Test-Path -LiteralPath $iso -PathType Leaf)) {
    throw "The Aero-enabled ISO is missing: $iso. Build it with .\scripts\Build-Phase9A.ps1 first."
}

$qemu = Get-Qemu
$arguments = @(
    '-machine', 'q35,i8042=off',
    '-accel', $Accel,
    '-m', '128M',
    '-smp', '1',
    '-cdrom', $iso,
    '-boot', 'order=d',
    '-display', 'gtk,zoom-to-fit=on,keep-aspect-ratio=on',
    '-serial', 'stdio',
    '-monitor', 'none',
    '-no-reboot',
    '-no-shutdown',
    '-device', 'qemu-xhci,id=xhci',
    '-device', 'usb-kbd,id=keys,bus=xhci.0,port=1',
    '-device', 'usb-mouse,id=mouse,bus=xhci.0,port=2'
)

$displayArguments = foreach ($argument in $arguments) {
    if ($argument -match '[\s"]') { '"' + $argument.Replace('"', '\"') + '"' }
    else { $argument }
}
Write-Host ('QEMU command: & "{0}" {1}' -f $qemu, ($displayArguments -join ' '))
Write-Host "QEMU accelerator: $Accel"
Write-Host 'QEMU display: GTK with aspect ratio locked for uniform pointer scaling.'
Write-Host 'At the Seyrix shell, enter: aerocomp'
Write-Host 'Close QEMU or press Ctrl+C here to stop the session.'

& $qemu @arguments
if ($LASTEXITCODE -ne 0) {
    throw "QEMU exited with code $LASTEXITCODE."
}
