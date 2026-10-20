param([switch]$HostOnly,[switch]$Qemu,[ValidatePattern('^phase9a(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase9a')
. "$PSScriptRoot/../scripts/Common.ps1"
if($HostOnly -and $Qemu) { throw 'Choose HostOnly or Qemu, not both.' }
$summary=[ordered]@{status='RUNNING';hostPassed=$false;qemuRamMiB=@();biosPassed=$false;uefiPassed=$false;uefiSkipped=$false}
$evidence=Join-Path $script:Build "verification/$EvidenceName"
New-Item -ItemType Directory -Force $evidence | Out-Null
try {
    & "$PSScriptRoot/Phase9AHost.ps1" -EvidenceName $EvidenceName
    & "$PSScriptRoot/Phase8FHost.ps1" -EvidenceName 'phase8f-9a'
    & "$PSScriptRoot/Phase8GHost.ps1" -EvidenceName "$EvidenceName-ipc"
    $summary.hostPassed=$true
    if(!$HostOnly) {
        & "$script:Root/scripts/Build-Phase9A.ps1"
        $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
        $qemuPath=Get-Qemu
        foreach($ram in @(64,128,256)) {
            Invoke-Tool $python @("$PSScriptRoot/phase9a_qemu.py",$qemuPath,"$script:Build/seyrix.iso",[string]$ram,'bios',$EvidenceName)
            $summary.qemuRamMiB+= $ram
        }
        $summary.biosPassed=$true
        try {
            $firmware=Get-UefiFirmware
            Invoke-Tool $python @("$PSScriptRoot/phase9a_qemu.py",$qemuPath,"$script:Build/seyrix.iso",'128','uefi',$EvidenceName,$firmware.Code,$firmware.Vars)
            $summary.uefiPassed=$true
        } catch {
            if($_.Exception.Message -match 'Missing UEFI firmware') {
                $summary.uefiSkipped=$true
                Write-Host "UEFI run skipped: $($_.Exception.Message)"
            } else { throw }
        }
    }
    $summary.status=if($HostOnly) {'HOST_PASS'} elseif($summary.biosPassed -and ($summary.uefiPassed -or $summary.uefiSkipped)) {'PASS'} else {'FAIL'}
} catch {
    $summary.status='FAIL';$summary.error=$_.Exception.Message;throw
} finally {
    $summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $evidence 'runner-summary.json') -Encoding ascii
}
Write-Host "Phase 9A result: $($summary.status)."
