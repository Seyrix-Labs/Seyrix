param([string]$EvidenceDirectory='')
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$EvidenceDirectory) { $EvidenceDirectory="$script:Build/verification/early-framebuffer" }
New-Item -ItemType Directory -Force -Path $EvidenceDirectory | Out-Null
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$firmware=Get-UefiFirmware
$colors=@('80,0,0','255,128,0','255,255,0','0,255,0','0,255,255','0,80,255','128,0,255','255,0,255','255,255,255','0,128,128','0,128,0')
function Check-Display {
    param([string]$Name,[int]$Stage,[string]$Color,[string]$Failure='')
    $folder=Join-Path $EvidenceDirectory $Name
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $vars=Join-Path $folder 'uefi-vars.fd'
    Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments=@("$PSScriptRoot/early_framebuffer.py",(Get-Qemu),$firmware.Code,$vars,"$script:Build/seyrix-usb.img",$folder,[string]$Stage,$Color)
    if ($Failure) { $arguments+=$Failure }
    Invoke-Tool $python $arguments
}
foreach ($stage in 1..11) {
    & "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint $stage -DisableNvme
    & "$PSScriptRoot/../scripts/New-UsbImage.ps1"
    Check-Display "stage-$stage" $stage $colors[$stage-1]
    if ($stage -eq 3) { Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination "$EvidenceDirectory/seyrix-entry-probe-uefi.img" -Force }
}
Copy-Item -LiteralPath "$script:Build/seyrix-usb.img" -Destination "$EvidenceDirectory/seyrix-early-framebuffer-uefi.img" -Force
& "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint 0 -Regression -Test PageFault -DisableNvme
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
Check-Display 'page-fault' 9 '255,0,0' '14'
& "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint 0 -Regression -Test MissingResponse -DisableNvme
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
$code=(& $python -c "n=2166136261; s=b'Missing required Limine response'; exec('for c in s: n=((n^c)*16777619)&0xffffffff'); print(n)")
if ($LASTEXITCODE -ne 0) { throw 'Failure-code calculation failed.' }
Check-Display 'missing-response' 4 '255,64,192' ([string]$code)
& "$PSScriptRoot/../scripts/Build.ps1" -EarlyFramebufferDiagnostic -BootCheckpoint 0 -Regression -Test InvalidOpcode -DisableNvme
& "$PSScriptRoot/../scripts/New-UsbImage.ps1"
Check-Display 'pre-tss-invalid-opcode' 3 '255,0,0' '6'
Write-Host 'PASS: all eleven UEFI/no-COM1 framebuffer milestones and safe panic/exception colors/codes.'
