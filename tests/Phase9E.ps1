param([switch]$HostOnly)
. "$PSScriptRoot/../scripts/Common.ps1"
$evidence=Join-Path $script:Build 'verification/phase9e'
New-Item -ItemType Directory -Force $evidence | Out-Null
$summary=[ordered]@{status='RUNNING';hostPassed=$false;qemuConfigurations=@();isoPassed=$false}
try {
    & "$PSScriptRoot/Phase9D.ps1" -HostOnly
    & "$PSScriptRoot/Phase9EHost.ps1"
    $summary.hostPassed=$true
    if(!$HostOnly) {
        & "$script:Root/scripts/Build-Phase9A.ps1"
        $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
        $qemuPath=Get-Qemu
        foreach($ram in @(64,128,256)) {
            Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",[string]$ram,'bios','phase9e')
            $summary.qemuConfigurations+="BIOS $ram MiB"
        }
        $firmware=Get-UefiFirmware
        Invoke-Tool $python @("$PSScriptRoot/phase9c_qemu.py",$qemuPath,"$script:Build/seyrix.iso",'128','uefi','phase9e',$firmware.Code,$firmware.Vars)
        $summary.qemuConfigurations+='UEFI 128 MiB'
        if(!(Test-Path -LiteralPath "$script:Build/seyrix.iso" -PathType Leaf)) { throw 'Canonical ISO is missing after QEMU verification.' }
        $summary.isoPassed=$true
    }
    $summary.status=if($HostOnly) {'HOST_PASS'} elseif($summary.isoPassed -and $summary.qemuConfigurations.Count -eq 4) {'PASS'} else {'FAIL'}
} catch {
    $summary.status='FAIL';$summary.error=$_.Exception.Message;throw
} finally {
    $summary | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $evidence 'runner-summary.json') -Encoding ascii
}
Write-Host "Phase 9E result: $($summary.status)."
