param([switch]$DualController,[switch]$MultipleNamespaces,[switch]$Uefi,[ValidateSet(512,4096)][int]$Sector=512,[ValidateSet('MSI-X','INTx')][string]$ExpectedIrq='MSI-X',[string]$BootImage='')
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$BootImage) { $BootImage="$script:Build/seyrix.iso" }
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$tag="$Sector"+$(if ($DualController) {'-dual'} else {''})+$(if ($MultipleNamespaces) {'-multi'} else {''})+$(if ($Uefi) {'-uefi'} else {'-bios'})
if ($ExpectedIrq -eq 'INTx') { $tag+='-intx' }
$dir="$script:Build/verification/phase7a"
New-Item -ItemType Directory -Force $dir | Out-Null
$image="$dir/disk-$Sector.img"
Invoke-Tool $python @("$PSScriptRoot/storage_image.py",$image,'--sector',[string]$Sector)
$hash=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
$serial="$dir/$tag-serial.log"; $errorLog="$dir/$tag-qemu.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial }
$arguments=@('-machine q35','-accel tcg','-m 128M','-smp 1',('-cdrom "{0}"' -f $BootImage),'-boot d','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),
    '-device nvme,id=nvme0,serial=SEYRIX0000',('-drive if=none,id=disk0,format=raw,readonly=on,file="{0}"' -f $image),"-device nvme-ns,drive=disk0,bus=nvme0,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector")
$expected=1
if ($MultipleNamespaces) {
    $arguments+=@(('-drive if=none,id=disk1,format=raw,readonly=on,file="{0}"' -f $image),"-device nvme-ns,drive=disk1,bus=nvme0,nsid=3,logical_block_size=$Sector,physical_block_size=$Sector"); ++$expected
}
if ($DualController) {
    $arguments+=@('-device nvme,id=nvme1,serial=SEYRIX0001',('-drive if=none,id=disk2,format=raw,readonly=on,file="{0}"' -f $image),"-device nvme-ns,drive=disk2,bus=nvme1,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector"); ++$expected
}
if ($Uefi) {
    $firmware=Get-UefiFirmware; $vars="$dir/$tag-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"','-drive if=pflash,format=raw,file="'+$vars+'"')
}
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $errorLog -WindowStyle Hidden -PassThru
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(60)
    do {
        $text=''; if (Test-Path -LiteralPath $serial) { $text=''+(Get-Content -LiteralPath $serial -Raw) }
        if ($text -match 'PANIC|Unhandled kernel exception|NVMe failed') { throw $text }
        if ($text.Contains('PASS: Phase7A storage complete.')) { break }
        if ($qemu.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw "Storage QEMU timeout: $text $(Get-Content -LiteralPath $errorLog -Raw)" }
        Start-Sleep -Milliseconds 100
    } while ($true)
    $hex='{0:x16}' -f $expected
    if (!$text.Contains("Phase7A namespaces: 0x$hex") -or !$text.Contains("NVMe IRQ: $ExpectedIrq") -or !$text.Contains('NVMe resources: quiesced and released.') -or !$text.Contains('Phase7A invariants failed: 0x0000000000000000')) { throw "Storage matrix assertions: $text" }
    Write-Host "PASS: NVMe $tag namespaces=$expected GPT/PRP/partition stress."
} finally { if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }

if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $hash) { throw "NVMe read fixture changed." }
