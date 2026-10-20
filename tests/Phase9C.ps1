param([switch]$HostOnly,[ValidatePattern('^phase9c(?:-[a-z0-9]+)?$')][string]$EvidenceName='phase9c')
. "$PSScriptRoot/../scripts/Common.ps1"
$summary=[ordered]@{status='RUNNING';hostPassed=$false;qemuRamMiB=@();biosPassed=$false;uefiPassed=$false}
$evidence=Join-Path $script:Build "verification/$EvidenceName"
New-Item -ItemType Directory -Force $evidence | Out-Null
try {
    & "$PSScriptRoot/Phase9B.ps1" -HostOnly -EvidenceName 'phase9b-regression'
    & "$PSScriptRoot/Phase9CHost.ps1" -EvidenceName $EvidenceName
    $summary.hostPassed=$true
    if(!$HostOnly) {
        & "$script:Root/scripts/Build-Phase9A.ps1"
        $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
        $qemuPath=Get-Qemu
        foreach($ram in @(64,128,256)) {
            Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",[string]$ram,'bios',$EvidenceName)
            $summary.qemuRamMiB+=$ram
        }
        $summary.biosPassed=$true
        $firmware=Get-UefiFirmware
        Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",'128','uefi',$EvidenceName,$firmware.Code,$firmware.Vars)
        $summary.uefiPassed=$true
    }
    $summary.status=if($HostOnly) {'HOST_PASS'} elseif($summary.biosPassed -and $summary.uefiPassed) {'PASS'} else {'FAIL'}
} catch {
    $summary.status='FAIL';$summary.error=$_.Exception.Message;throw
} finally {
    $summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $evidence 'runner-summary.json') -Encoding ascii
}
Write-Host "Phase 9C result: $($summary.status)."
