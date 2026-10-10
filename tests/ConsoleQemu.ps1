param([string]$Tag='after-bios',[switch]$Uefi,[switch]$NoSerial,[switch]$Baseline,[switch]$Usb,[switch]$BenchmarkOnly,[string]$Iso='',[string]$RawImage='')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
if (!$Iso) { $Iso="$script:Build/seyrix.iso" }
$arguments=@("$PSScriptRoot/console_qemu.py",'--qemu',(Get-Qemu),'--iso',$Iso,'--out',"$script:Build/verification/console/$Tag")
if ($Uefi) { $firmware=Get-UefiFirmware; $arguments+=@('--uefi-code',$firmware.Code,'--uefi-vars',$firmware.Vars) }
if ($NoSerial) { $arguments+='--no-serial' }
if ($Baseline) { $arguments+='--baseline' }
if ($Usb) { $arguments+='--usb' }
if ($RawImage) { $arguments+=@('--raw-image',$RawImage) }
if ($BenchmarkOnly) { $arguments+='--benchmark-only' }
Invoke-Tool $python $arguments
