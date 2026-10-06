param([switch]$SkipBuild, [ValidateSet('Both','BIOS','UEFI')][string]$Firmware='Both',
    [ValidateSet(64,128,256)][int[]]$MemoryMiB=@(64,128,256), [switch]$NoVga, [switch]$NoSerial)
. "$PSScriptRoot/../scripts/Common.ps1"
& "$PSScriptRoot/Acpi.ps1"
if (!$SkipBuild) {
    & "$PSScriptRoot/../scripts/Build.ps1" -Phase6B1
    & "$PSScriptRoot/../scripts/New-Image.ps1"
}
$python = if ($env:SEYRIX_PYTHON) { $env:SEYRIX_PYTHON } else { Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe' }
New-Item -ItemType Directory -Force "$script:Build/verification/phase6b1" | Out-Null
foreach ($uefi in @($false,$true)) {
    if (($Firmware -eq 'BIOS' -and $uefi) -or ($Firmware -eq 'UEFI' -and !$uefi)) { continue }
    foreach ($ram in $MemoryMiB) {
        $tag = $(if ($uefi) {'uefi'} else {'bios'})+"-$ram"
        if ($NoSerial) { $tag += '-no-com1' }
        if ($NoVga) { $tag += '-no-vga' }
        $directory = "$script:Build/verification/phase6b1/$tag"
        New-Item -ItemType Directory -Force $directory | Out-Null
        foreach ($name in @('serial.log','state.bin','results.json','unsupported.json','memsave-reply.json','framebuffer.ppm')) {
            $artifact = Join-Path $directory $name
            if (Test-Path -LiteralPath $artifact) { Remove-Item -LiteralPath $artifact -Force }
        }
        $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
        $listener.Start(); $port = $listener.LocalEndpoint.Port; $listener.Stop()
        $arguments = @('-machine q35','-accel tcg',"-m ${ram}M",'-smp 1','-display none',
            ('-serial "file:{0}"' -f "$directory/serial.log"),'-no-reboot','-no-shutdown',
            ('-cdrom "{0}"' -f "$script:Build/seyrix.iso"),'-boot d',"-qmp tcp:127.0.0.1:${port},server=on,wait=off")
        if ($NoVga) { $arguments += @('-vga none') }
        if ($NoSerial) {
            $arguments = @($arguments | Where-Object { $_ -notlike '-serial *' }) + '-serial none'
            $mapText = Get-Content "$script:Build/kernel.map" -Raw
            if ($mapText -notmatch '(?m)^([0-9a-f]+)\s+[0-9a-f]+\s+1000\s+1\s+evidence\s*$') { throw 'Missing linked evidence symbol.' }
            $evidenceVa = '0x'+$Matches[1]
        }
        if ($uefi) {
            $uefiFiles = Get-UefiFirmware
            Copy-Item -LiteralPath $uefiFiles.Vars -Destination "$directory/vars.fd" -Force
            $arguments += @('-drive if=pflash,format=raw,readonly=on,file="'+$uefiFiles.Code+'"',
                '-drive if=pflash,format=raw,file="'+"$directory/vars.fd"+'"')
        }
        $qemu = Start-Process -FilePath (Get-Qemu) -ArgumentList $arguments -RedirectStandardError "$directory/qemu.log" -WindowStyle Hidden -PassThru
        $client = [Net.Sockets.TcpClient]::new()
        try {
            $until = [DateTime]::UtcNow.AddSeconds(45)
            while (!$client.Connected) {
                try { $client.Connect('127.0.0.1',$port) } catch { if ([DateTime]::UtcNow -gt $until) { throw }; Start-Sleep -Milliseconds 100 }
            }
            $stream = $client.GetStream(); $stream.ReadTimeout = 5000
            $reader = [IO.StreamReader]::new($stream); $writer = [IO.StreamWriter]::new($stream); $writer.AutoFlush = $true
            $null = $reader.ReadLine()
            function Qmp($message) {
                $writer.WriteLine(($message | ConvertTo-Json -Depth 10 -Compress))
                do { $reply = $reader.ReadLine() | ConvertFrom-Json } while ($reply.PSObject.Properties.Name -contains 'event')
                if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json) }
                return $reply
            }
            $null = Qmp @{execute='qmp_capabilities'}
            do {
                if ($NoSerial) {
                    $dumpReply = Qmp @{execute='human-monitor-command';arguments=@{'command-line'= ('memsave {0} 4096 "{1}"' -f $evidenceVa,("$directory/state.bin" -replace '\\','/'))}}
                    $dumpReply | ConvertTo-Json | Set-Content -LiteralPath "$directory/memsave-reply.json" -Encoding utf8
                    if (Test-Path "$directory/state.bin") {
                        $snapshot = [IO.File]::ReadAllBytes("$directory/state.bin")
                        if ($snapshot.Length -eq 4096 -and [BitConverter]::ToUInt64($snapshot,4088) -eq 0x5345583656310001) { break }
                    }
                    if ($qemu.HasExited -or [DateTime]::UtcNow -gt $until) {
                        $null = Qmp @{execute='human-monitor-command';arguments=@{'command-line'= ('screendump "{0}"' -f ("$directory/framebuffer.ppm" -replace '\\','/'))}}
                        throw "No-COM1 evidence timeout: $tag"
                    }
                    Start-Sleep -Milliseconds 100; continue
                }
                $text = ''; if (Test-Path "$directory/serial.log") { $text = [string](Get-Content "$directory/serial.log" -Raw) }
                $plain = if ($text) { $text -replace '\x1b\[[0-9;=]*[A-Za-z]','' } else {''}
                if ($uefi -and $ram -eq 64 -and $plain.Contains('PANIC: High memory allocator: Out of memory') -and !$plain.Contains('Seyrix Kernel')) {
                    @{status='UNSUPPORTED';layer='pinned Limine v10 UEFI bootloader';ramMiB=64;reason='Reserves 64 MiB for firmware before loading kernel'} |
                        ConvertTo-Json | Set-Content -LiteralPath "$directory/unsupported.json" -Encoding utf8
                    Write-Host 'UNSUPPORTED: UEFI 64 MiB stops in pinned Limine before Seyrix entry; not counted as a kernel pass.'
                    break
                }
                if ($plain -match 'PANIC|SEYRIX EXCEPTION') { throw $plain }
                if ($text -and $text.Contains('PASS: Phase6B1 complete.')) { break }
                if ($qemu.HasExited -or [DateTime]::UtcNow -gt $until) { throw "Phase6B1 boot timeout: $tag" }
                Start-Sleep -Milliseconds 100
            } while ($true)
            if (!$NoSerial -and $plain.Contains('PANIC: High memory allocator: Out of memory')) { continue }
            $null = Qmp @{execute='stop'}
            if (!$NoSerial) {
                if ($text -notmatch 'Phase6B1 evidence physical: 0x([0-9a-f]+)') { throw 'Missing evidence pointer.' }
                $physical = [Convert]::ToUInt64($Matches[1],16)
            }
            function Dump($address,$size,$name) {
                $null = Qmp @{execute='pmemsave';arguments=@{val=$address;size=$size;filename="$directory/$name"}}
            }
            if (!$NoSerial) { Dump $physical 4096 'state.bin' }
            $state = [IO.File]::ReadAllBytes("$directory/state.bin")
            Dump ([BitConverter]::ToUInt64($state,16)) 36 'rsdp.bin'
            Dump ([BitConverter]::ToUInt64($state,24)) 4096 'root.bin'
            $root = [IO.File]::ReadAllBytes("$directory/root.bin")
            $length = [BitConverter]::ToUInt32($root,4)
            if ($length -lt 36 -or $length -gt 4096) { throw 'Invalid dumped root length.' }
            $stride = if ([BitConverter]::ToUInt64($state,48)) {8} else {4}
            for ($offset = 36; $offset -lt $length; $offset += $stride) {
                $address = if ($stride -eq 8) {[BitConverter]::ToUInt64($root,$offset)} else {[BitConverter]::ToUInt32($root,$offset)}
                Dump $address 4096 "table-$offset.bin"
            }
            Invoke-Tool $python @("$PSScriptRoot/phase6b1_state.py",$directory)
            if ($NoSerial -and !$NoVga) {
                $null = Qmp @{execute='human-monitor-command';arguments=@{'command-line'= ('screendump "{0}"' -f ("$directory/framebuffer.ppm" -replace '\\','/'))}}
                if (!(Test-Path -LiteralPath "$directory/framebuffer.ppm")) { throw 'Missing no-COM1 framebuffer evidence.' }
            }
            Write-Host "PASS: Phase6B1 live $tag firmware state and IOAPIC runtime proof."
        } finally {
            $client.Dispose()
            if (!$qemu.HasExited) { Stop-Process -Id $qemu.Id -Force; $qemu.WaitForExit() }
        }
    }
}
