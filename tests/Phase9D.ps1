param([switch]$HostOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
$evidenceName='phase9d'
$evidence=Join-Path $script:Build "verification/$evidenceName"
New-Item -ItemType Directory -Force $evidence | Out-Null
$summary=[ordered]@{status='RUNNING';hostPassed=$false;qemuRamMiB=@();biosPassed=$false;uefiPassed=$false}
try {
    & "$PSScriptRoot/Phase9B.ps1" -HostOnly -EvidenceName 'phase9b-regression'
    & "$PSScriptRoot/Phase9CHost.ps1" -EvidenceName $evidenceName
    $summary.hostPassed=$true
    if(!$HostOnly) {
        & "$script:Root/scripts/Build-Phase9A.ps1"
        $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
        $qemuPath=Get-Qemu
        foreach($ram in @(64,128,256)) {
            Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",[string]$ram,'bios',$evidenceName)
            $summary.qemuRamMiB+=$ram
        }
        $summary.biosPassed=$true
        $firmware=Get-UefiFirmware
        Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",'128','uefi',$evidenceName,$firmware.Code,$firmware.Vars)
        $summary.uefiPassed=$true
    }
    $summary.status=if($HostOnly) {'HOST_PASS'} elseif($summary.biosPassed -and $summary.uefiPassed) {'PASS'} else {'FAIL'}
} catch {
    $summary.status='FAIL';$summary.error=$_.Exception.Message;throw
} finally {
    $summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $evidence 'runner-summary.json') -Encoding ascii
}
Write-Host "Phase 9D result: $($summary.status)."
