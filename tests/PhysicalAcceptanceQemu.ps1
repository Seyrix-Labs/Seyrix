param([Parameter(Mandatory=$true)][string]$ArtifactDirectory,[string]$Cases='accepted,usb,no-confirm,enter,cancel,invalid,stale,final-cancel,serial,wwn,port,controller,capacity,model,duplicate,absent,overlap,corrupt,mismatch,signatures,gpt-signature,cross-signature,unknown,write-error,flush-error')
. "$PSScriptRoot/../scripts/Common.ps1"
$firmware=Get-UefiFirmware
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
Invoke-Tool $python @("$PSScriptRoot/physical_acceptance_qemu.py",'--qemu',(Get-Qemu),'--image',"$ArtifactDirectory/seyrix-phase7d-acceptance-uefi.img",'--code',$firmware.Code,'--vars',$firmware.Vars,'--out',"$ArtifactDirectory/verification",'--cases',$Cases)
