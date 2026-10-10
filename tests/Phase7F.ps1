param([ValidateRange(1,1000)][int]$Iterations=2, [switch]$SkipFaults)
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if($env:SEYRIX_PYTHON){$env:SEYRIX_PYTHON}else{Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$fw=Get-UefiFirmware
function Test-BootMatrix([string]$Name, [string[]]$Extra) {
    Invoke-Tool $python (@("$PSScriptRoot/phase7f_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--image',"$script:Build/seyrix-usb.img",'--kernel',"$script:Build/seyrix-kernel.elf",'--code',$fw.Code,'--vars',$fw.Vars,'--out',"$script:Build/verification/phase7f/$Name")+$Extra)
}
try {
    if (!$SkipFaults) {
        & "$script:Root/scripts/Build.ps1" -BootCheckpoint 0 -NoFramebuffer
        & "$script:Root/scripts/New-Image.ps1"
        & "$script:Root/scripts/New-UsbImage.ps1"
        Test-BootMatrix 'no-framebuffer' @('--iterations','1','--single','--no-framebuffer')
        foreach($fault in @('Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout')) {
            & "$script:Root/scripts/Build.ps1" -BootCheckpoint 0 -UsbFault $fault
            & "$script:Root/scripts/New-Image.ps1"
            & "$script:Root/scripts/New-UsbImage.ps1"
            $expected=@{Bar='malformed/unsupported MMIO BAR';Reset='controller reset timeout';Cnr='controller-not-ready timeout';Capability='unsupported capabilities/firmware handoff';CommandError='command/transfer failed or timed out';CompletionTimeout='command/transfer failed or timed out'}
            Test-BootMatrix "usb-$fault" @('--iterations','1','--single','--expect',$expected[$fault])
        }
    }
} finally {
    & "$script:Root/scripts/Build.ps1" -BootCheckpoint 0
    & "$script:Root/scripts/New-Image.ps1"
    & "$script:Root/scripts/New-UsbImage.ps1"
}
& "$PSScriptRoot/Inspect-Elf.ps1"
& "$PSScriptRoot/Inspect-Initramfs.ps1"
& "$PSScriptRoot/Inspect-UsbImage.ps1"
Test-BootMatrix 'production' @('--iterations',"$Iterations")
