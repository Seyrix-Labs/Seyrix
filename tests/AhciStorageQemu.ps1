param([switch]$MultipleDisks,[switch]$Uefi,[ValidateSet(512)][int]$Sector=512,[ValidateSet('MSI','INTx')][string]$ExpectedIrq='MSI',[string]$BootImage='')
. "$PSScriptRoot/../scripts/Common.ps1"
if (!$BootImage) { $BootImage="$script:Build/seyrix.iso" }
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$tag="$Sector"+$(if ($MultipleDisks) {'-multi'} else {''})+$(if ($Uefi) {'-uefi'} else {'-bios'})
if ($ExpectedIrq -eq 'INTx') { $tag+='-intx' }
$dir="$script:Build/verification/phase7c1"
New-Item -ItemType Directory -Force $dir | Out-Null
$image="$dir/disk-$Sector.img"
Invoke-Tool $python @("$PSScriptRoot/storage_image.py",$image,'--sector',[string]$Sector)
$serial="$dir/stress-$tag-serial.log"; $errorLog="$dir/stress-$tag-qemu.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial }
$arguments=@('-machine q35','-accel tcg','-m 128M','-smp 1',('-cdrom "{0}"' -f $BootImage),'-boot d','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),
    ('-drive if=none,id=disk0,format=raw,snapshot=on,file="{0}"' -f $image),"-device ide-hd,drive=disk0,bus=ide.0,serial=SEYRIX7CP0")
$expected=1
if ($MultipleDisks) {
    $arguments+=@(('-drive if=none,id=disk1,format=raw,snapshot=on,file="{0}"' -f $image),"-device ide-hd,drive=disk1,bus=ide.1,serial=SEYRIX7CP1"); ++$expected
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
        if ($text.Contains('PASS: Phase7C1 storage complete.')) { break }
        if ($qemu.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw "Storage QEMU timeout: $text $(Get-Content -LiteralPath $errorLog -Raw)" }
        Start-Sleep -Milliseconds 100
    } while ($true)
    $hex='{0:x16}' -f $expected
    if (!$text.Contains("Phase7A namespaces: 0x$hex") -or !$text.Contains("AHCI IRQ: $ExpectedIrq") -or !$text.Contains('AHCI resources: quiesced and released.') -or !$text.Contains('Phase7A invariants failed: 0x0000000000000000')) { throw "Storage matrix assertions: $text" }
    Write-Host "PASS: AHCI $tag namespaces=$expected GPT/bounce/partition stress, IRQ completion and full DMA/IRQ/PMM cleanup."
} finally { if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }
