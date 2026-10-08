param([switch]$Uefi,[switch]$Intx,[ValidateSet(512,4096)][int]$Sector=512)
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$dir="$script:Build/verification/phase7d"; New-Item -ItemType Directory -Force $dir | Out-Null
$tag=$(if ($Uefi) {'uefi'} else {'bios'})+$(if ($Intx) {'-intx'} else {'-default'})+"-$Sector"
$images=@(); $hashes=@()
foreach ($backend in @('nvme','sata','usb','virtio')) {
    $image="$dir/$tag-$backend.img"
    $deviceSector=if ($backend -eq 'sata') {512} else {$Sector}
    Invoke-Tool $python @("$PSScriptRoot/storage_image.py",$image,'--sector',[string]$deviceSector)
    Invoke-Tool $python @('-c',"from pathlib import Path; p=Path(r'$image'); f=p.open('r+b'); f.seek(6000*$deviceSector); f.write(b'SEYRIX PHASE7D DISPOSABLE SCRATCH 6000..6255\x00'); f.close()")
    $images+=$image; $hashes+=(Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash
}
$serial="$dir/$tag-serial.log"; $errors="$dir/$tag-qemu.log"
if (Test-Path -LiteralPath $serial) { Remove-Item -LiteralPath $serial }
$arguments=@('-machine q35,i8042=off','-accel tcg','-m 512M','-smp 1','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),('-cdrom "'+$script:Build+'/seyrix.iso"'),'-boot d',
 '-device nvme,id=nvme0,serial=PHASE7D',('-drive if=none,id=nd,format=raw,file="'+$images[0]+'"'),("-device nvme-ns,drive=nd,bus=nvme0,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector"),
 ('-drive if=none,id=sd,format=raw,file="'+$images[1]+'"'),("-device ide-hd,drive=sd,bus=ide.1,logical_block_size=512,physical_block_size=512,discard_granularity=512"),
 '-device qemu-xhci,id=xhci','-device usb-kbd,bus=xhci.0,port=1',('-drive if=none,id=ud,format=raw,file="'+$images[2]+'"'),("-device usb-storage,drive=ud,bus=xhci.0,port=2,logical_block_size=$Sector,physical_block_size=$Sector"),
 ('-drive if=none,id=vd,format=raw,file="'+$images[3]+'"'),("-device virtio-blk-pci,disable-legacy=on,drive=vd,logical_block_size=$Sector,physical_block_size=$Sector"+$(if ($Intx) {',vectors=0'} else {''})))
if ($Uefi) { $firmware=Get-UefiFirmware; $vars="$dir/$tag-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force; $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"','-drive if=pflash,format=raw,file="'+$vars+'"') }
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $errors -WindowStyle Hidden -PassThru
try {
 $deadline=[DateTime]::UtcNow.AddSeconds(60)
 do {
    $output=''; if (Test-Path -LiteralPath $serial) { $output=''+(Get-Content -LiteralPath $serial -Raw) }
    if ($output -match 'PANIC|Unhandled kernel exception') { throw $output }
    if ($output.Contains('PASS: Phase7D four backends write/readback/exact restoration.')) { break }
    if ($qemu.HasExited -or [DateTime]::UtcNow -gt $deadline) { throw "Phase7D timeout: $output $(Get-Content -LiteralPath $errors -Raw)" }
    Start-Sleep -Milliseconds 100
 } while ($true)
} finally { if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }
$results=@()
for ($i=0;$i -lt 4;$i++) {
    $after=(Get-FileHash -LiteralPath $images[$i] -Algorithm SHA256).Hash
    if ($after -ne $hashes[$i]) { throw "Restoration hash differs: $($images[$i])" }
    $results+=@{backend=@('NVMe','AHCI','USB','VirtIO')[$i];sectorSize=$(if ($i -eq 1) {512} else {$Sector});image=$images[$i];before=$hashes[$i];after=$after}
}
@{status='PASS';firmware=$(if ($Uefi) {'UEFI'} else {'BIOS'});irq=$(if ($Intx) {'forced INTx for NVMe/AHCI/VirtIO'} else {'default'});sectorSize=$Sector;restoration=$results} |
    ConvertTo-Json -Depth 5 | Set-Content "$dir/$tag-results.json"
Write-Host "PASS: Phase7D $tag four production backends and four SHA256 restoration hashes."


