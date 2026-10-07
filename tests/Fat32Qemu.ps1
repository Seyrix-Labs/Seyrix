param([ValidateSet(512,4096)][int]$Sector=512,[switch]$Uefi,[string]$ExpectedIrq='MSI-X',[ValidateSet('none','root-loop','premature')][string]$Fault='none')
. "$PSScriptRoot/../scripts/Common.ps1"
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
$dir="$script:Build/verification/phase7b"; New-Item -ItemType Directory -Force $dir | Out-Null
$image="$dir/nvme-$Sector-$Fault.img"
Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector',[string]$Sector,'--gpt')
$manifest=Get-Content ($image -replace '\.img$','.json') -Raw | ConvertFrom-Json
$tag="$Sector-$ExpectedIrq"+$(if ($Uefi) {'-uefi'} else {'-bios'})
if ($Fault -ne 'none') { $tag+='-'+$Fault }
$serial="$dir/$tag-serial.log"; $errorLog="$dir/$tag-qemu.log"
if (Test-Path $serial) { Remove-Item -LiteralPath $serial }
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0); $listener.Start(); $port=$listener.LocalEndpoint.Port; $listener.Stop()
$arguments=@('-machine q35','-accel tcg','-m 128M','-smp 1',('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d','-display none','-monitor none','-no-reboot','-no-shutdown',('-serial "file:{0}"' -f $serial),"-qmp tcp:127.0.0.1:${port},server=on,wait=off",
    '-device nvme,id=nvme0,serial=SEYRIX7B',('-drive if=none,id=disk0,format=raw,readonly=on,aio=threads,file="{0}"' -f $image),"-device nvme-ns,drive=disk0,bus=nvme0,nsid=1,logical_block_size=$Sector,physical_block_size=$Sector")
if ($Uefi) {
    $firmware=Get-UefiFirmware; $vars="$dir/$tag-vars.fd"; Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
    $arguments+=@('-drive if=pflash,format=raw,readonly=on,file="'+$firmware.Code+'"','-drive if=pflash,format=raw,file="'+$vars+'"')
}
$qemu=Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError $errorLog -WindowStyle Hidden -PassThru
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) { try { $client.Connect('127.0.0.1',$port) } catch { if ([DateTime]::UtcNow -gt $deadline) { throw }; Start-Sleep -Milliseconds 100 } }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true; $null=$reader.ReadLine()
    function Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
        do { $reply=$reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json) }; return $reply
    }
    $null=Qmp @{execute='qmp_capabilities'}
    function AwaitText($text,$after=0) {
        $until=[DateTime]::UtcNow.AddSeconds(60)
        do {
            $s=''; if (Test-Path $serial) { $s=""+(Get-Content -LiteralPath $serial -Raw) }
            if ($s -match 'PANIC|Unhandled kernel exception') { throw $s }
            if ($s.Length -ge $after -and $s.Substring($after).Contains($text)) { return $s }
            if ($qemu.HasExited) { throw "QEMU exited: $(Get-Content $errorLog -Raw)" }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Timed out waiting for $text : $s"
    }
    $boot=AwaitText '$ '
    if (!$boot.Contains("NVMe IRQ: $ExpectedIrq")) { throw 'Unexpected interrupt mode.' }
    if ($Fault -ne 'none') {
        Invoke-Tool $python @("$PSScriptRoot/fat32_image.py",$image,'--sector',[string]$Sector,'--gpt','--fault',$Fault,'--inject')
    }
    $keys=@{' '='spc'; '/'='slash'; '.'='dot'; '-'='minus'; '_'='shift-minus'; '~'='shift-grave_accent'; "`n"='ret'}
    function Command($command,$expected) {
        $offset=([string](Get-Content $serial -Raw)).Length
        foreach ($c in ($command+"`n").ToCharArray()) {
            $key=[string]$c
            if ($keys.ContainsKey($key)) { $key=$keys[$key] } elseif ($key -cmatch '^[A-Z]$') { $key='shift-'+$key.ToLowerInvariant() }
            $null=Qmp @{execute='human-monitor-command'; arguments=@{'command-line'="sendkey $key 5"}}
            Start-Sleep -Milliseconds 20
        }
        $null=AwaitText $expected $offset; if ($command -ne 'exit') { $null=AwaitText '$ ' $offset }
    }
    Command 'storage' 'GPT partitions: 1'
    Command 'mount nvme0n1 /' 'Mount failed:'
    Command 'cat /etc/seyrix-release' 'Seyrix'
    if ($Fault -eq 'root-loop') {
        Command 'mount nvme0n1p1 /' 'Mount failed:'
        Command 'cat /etc/seyrix-release' 'Seyrix'
        Command 'exit' 'Phase5C interactive session recovered.'
        Write-Host "PASS: Phase7B NVMe corrupt root chain mount rejection and exact lifecycle recovery $tag."
        return
    }
    Command 'mount nvme0n1p1 /' 'Mounted FAT32 read-only.'
    if ($Fault -eq 'premature') {
        Command 'cat /tests/large.bin' 'Cannot open file.'
        Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
        Command 'umount' 'Initramfs root restored.'
        Command 'exit' 'Phase5C interactive session recovered.'
        Write-Host "PASS: Phase7B NVMe corrupt file chain rejection and exact lifecycle recovery $tag."
        return
    }
    Command 'ls /' 'TAIL.TXT'
    Command 'ls /system' 'VERSION.TXT'
    Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'cat /system/version.txt' 'Seyrix Phase 7B read-only VFS'
    Command 'stat /hello.txt' "/hello.txt file bytes: $($manifest.'/hello.txt'.size)"
    $large=$manifest.'/tests/large.bin'
    Command 'checksum /tests/large.bin' "FNV1a64 $($large.fnv1a64) bytes $($large.size)"
    Command 'cat //system/../hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'cat /initramfs/etc/seyrix-release' 'Seyrix'
    Command '/initramfs/bin/fatfiletest' 'PASS: FAT32 native descriptors, offsets, EOF, usercopy, read-only rejection and leaked-exit probe.'
    Command 'umount' 'Initramfs root restored.'
    Command 'mount nvme0n1p1 /' 'Mounted FAT32 read-only.'
    Command 'cat /hello.txt' 'Seyrix Phase 7B FAT32 hello'
    Command 'umount' 'Initramfs root restored.'
    Command 'filetest' 'Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed'
    Command 'exit' 'Phase5C interactive session recovered.'
    $final=Get-Content $serial -Raw
    if ($final -notmatch 'Phase5C open handles final: 0x0000000000000000' -or $final -notmatch 'Phase5C process slots final: 0x0000000000000000') { throw 'Filesystem lifecycle accounting failed.' }
    Write-Host "PASS: Phase7B normal shell NVMe/GPT/FAT32/VFS $tag, ls/cat/stat/checksum, failed mount recovery and remount."
} finally { $client.Dispose(); if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force }; $qemu.WaitForExit() }
