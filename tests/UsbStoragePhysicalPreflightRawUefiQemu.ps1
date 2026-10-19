param([string]$Image='')
$ErrorActionPreference='Stop'
. "$PSScriptRoot/../scripts/Common.ps1"

$buildRoot=Join-Path $script:Build 'usb-storage-physical-preflight'
if (!$Image) { $Image=Join-Path $buildRoot 'seyrix-usb-physical-preflight-uefi.img' }
if (!(Test-Path -LiteralPath $Image -PathType Leaf)) { throw "Missing inventory-only raw USB image: $Image" }
$Image=[IO.Path]::GetFullPath($Image)
$markerPath=Join-Path $buildRoot 'physical-preflight-build.json'
$mapPath=Join-Path $buildRoot 'kernel.map'
$kernelPath=Join-Path $buildRoot 'seyrix-kernel.elf'
$initramfsPath=Join-Path $buildRoot 'initramfs.sxr'
foreach ($path in @($markerPath,$mapPath,$kernelPath,$initramfsPath)) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing inventory-only verification input: $path" }
}
$marker=Get-Content -LiteralPath $markerPath -Raw | ConvertFrom-Json
if (!$marker.read_only_physical_preflight -or $marker.contains_writer -or $marker.contains_block_registry -or
    $marker.contains_filesystem -or $marker.contains_partition_publisher -or $marker.physical_write_authorization -or
    $marker.expected_vpd83_identifier -or $marker.expected_usb_vid -or $marker.expected_usb_pid -or
    $marker.expected_inquiry_vendor -or $marker.expected_inquiry_product -or $marker.expected_inquiry_revision -or
    $marker.linked_symbol_audit.status -cne 'PASS') {
    throw 'UEFI QEMU test requires an unpinned inventory-only build with a passing linked-symbol audit.'
}
if ((Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne [string]$marker.linked_symbol_audit.kernel_map_sha256) {
    throw 'The physical-preflight link map does not match its linked-symbol audit.'
}

$efiPath=Join-Path (Assert-Limine) 'BOOTX64.EFI'
$efi=[IO.File]::ReadAllBytes($efiPath)
$kernel=[IO.File]::ReadAllBytes($kernelPath)
$config=[IO.File]::ReadAllBytes((Join-Path $script:Root 'tools/limine.conf'))
$initramfs=[IO.File]::ReadAllBytes($initramfsPath)
if (!('SeyrixUsbImage' -as [type])) { Add-Type -Path "$PSScriptRoot/../scripts/UsbImage.cs" }
[SeyrixUsbImage]::ValidateInventoryOnlyPreflight([IO.File]::ReadAllBytes($Image),$efi,$kernel,$config,$initramfs)
$imageHashBefore=(Get-FileHash -LiteralPath $Image -Algorithm SHA256).Hash.ToLowerInvariant()

$firmware=Get-UefiFirmware
$root=Join-Path $script:Build 'verification/usb-storage-physical-preflight-raw-uefi'
$runRoot=Join-Path $root ([guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $runRoot -Force | Out-Null
$vars=Join-Path $runRoot 'uefi-vars.fd'
Copy-Item -LiteralPath $firmware.Vars -Destination $vars -Force
$serial=Join-Path $runRoot 'serial.log'
$errors=Join-Path $runRoot 'qemu.log'
$blockstatsPath=Join-Path $runRoot 'blockstats.json'
$resultPath=Join-Path $runRoot 'result.json'
$listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
$listener.Start(); $port=[int]$listener.LocalEndpoint.Port; $listener.Stop()
$arguments=@(
    '-machine','q35,i8042=off','-accel','tcg','-m','256M','-smp','1','-display','none','-monitor','none','-no-reboot','-no-shutdown',
    '-serial',('file:{0}' -f $serial),'-qmp',"tcp:127.0.0.1:${port},server=on,wait=off",
    '-device','qemu-xhci,id=xhci',
    '-drive',('if=none,id=backend0,format=raw,readonly=on,file="{0}"' -f $Image),
    '-device','usb-storage,id=usbboot,drive=backend0,bus=xhci.0,port=1,removable=on,bootindex=1','-boot','order=c',
    '-drive',('if=pflash,format=raw,readonly=on,file="{0}"' -f $firmware.Code),
    '-drive',('if=pflash,format=raw,file="{0}"' -f $vars)
)
$launch=@{FilePath=(Get-Qemu);ArgumentList=$arguments;RedirectStandardError=$errors;PassThru=$true;WorkingDirectory=$runRoot}
if ($IsWindows) { $launch.WindowStyle='Hidden' }
$process=Start-Process @launch
$client=[Net.Sockets.TcpClient]::new()
try {
    $deadline=[DateTime]::UtcNow.AddSeconds(30)
    while (!$client.Connected) {
        try { $client.Connect('127.0.0.1',$port) }
        catch {
            $process.Refresh()
            if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) {
                $qemuText=if (Test-Path -LiteralPath $errors) { Get-Content -LiteralPath $errors -Raw } else { '' }
                throw "UEFI QEMU QMP connection failed: $qemuText"
            }
            Start-Sleep -Milliseconds 100
        }
    }
    $stream=$client.GetStream(); $stream.ReadTimeout=10000
    $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
    $null=$reader.ReadLine()
    function Send-Qmp($message) {
        $writer.WriteLine(($message | ConvertTo-Json -Depth 16 -Compress))
        do {
            $line=$reader.ReadLine()
            if ($null -eq $line) { throw 'QMP closed the UEFI QEMU connection.' }
            $reply=$line | ConvertFrom-Json
        } while ($reply.PSObject.Properties.Name -contains 'event')
        if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 12) }
        return $reply
    }
    function Await-Serial([string]$expected,[int]$seconds=120) {
        $until=[DateTime]::UtcNow.AddSeconds($seconds)
        do {
            $text=''
            if (Test-Path -LiteralPath $serial) {
                $serialData=Get-Content -LiteralPath $serial -Raw
                if ($null -ne $serialData) { $text=[string]$serialData }
            }
            if ($text -match 'PANIC|Unhandled kernel exception|Page fault') { throw "UEFI boot failed in the kernel: $text" }
            if ($text.Contains($expected)) { return $text }
            $process.Refresh()
            if ($process.HasExited) {
                $qemuText=if (Test-Path -LiteralPath $errors) { Get-Content -LiteralPath $errors -Raw } else { '' }
                throw "UEFI QEMU exited before '$expected': $qemuText $text"
            }
            Start-Sleep -Milliseconds 100
        } while ([DateTime]::UtcNow -lt $until)
        throw "Timed out waiting for '$expected' in $serial."
    }
    $null=Send-Qmp @{execute='qmp_capabilities'}
    $text=Await-Serial 'USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE'
    foreach ($markerText in @(
        'USB preflight: storage retained for read-only inventory; no block device registered.',
        'USB_PREFLIGHT_DEVICE_COUNT=1',
        'USB_PREFLIGHT_TARGET_AUTHORIZATION=NO_IDENTITY_PIN; CANDIDATE_STATUS_DOES_NOT_IDENTIFY_THE_PHYSICAL_DISK',
        'USB_PREFLIGHT_PARTITION_STATUS=NOT_TESTED',
        'USB_PREFLIGHT_READ_TEST=NOT_TESTED',
        'USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE')) {
        if (!$text.Contains($markerText)) { throw "UEFI raw-image boot omitted required inventory-only marker '$markerText'." }
    }
    if ($text -match 'USB_PREFLIGHT_READ_TEST=(PASS|FAIL)' -or $text -match 'USB_PREFLIGHT_TARGET_AUTHORIZATION=TARGET_CONFIRMED') {
        throw 'Unpinned UEFI inventory-only image entered target-specific inspection.'
    }
    $stats=(Send-Qmp @{execute='query-blockstats'}).return
    $stats | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $blockstatsPath -Encoding ascii
    $backend=@($stats | Where-Object { $_.device -ceq 'backend0' })
    if ($backend.Count -ne 1) { throw 'QMP did not report the raw UEFI boot image backing device.' }
    $usbStats=$backend[0].stats
    if ($null -eq $usbStats.flush_operations) { throw 'QMP omitted flush accounting for the raw USB backing device.' }
    if ($usbStats.wr_operations -ne 0 -or $usbStats.wr_bytes -ne 0 -or $usbStats.flush_operations -ne 0) {
        throw "QMP observed writes or flushes on the raw USB backing device: $($usbStats | ConvertTo-Json -Compress)"
    }
    $imageHashAfter=(Get-FileHash -LiteralPath $Image -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($imageHashAfter -cne $imageHashBefore) { throw 'The raw UEFI USB image changed during QEMU boot.' }
    $result=[ordered]@{
        status='PASS'
        boot='UEFI x64 from raw GPT/FAT32 USB image'
        image=$Image
        image_sha256_before=$imageHashBefore
        image_sha256_after=$imageHashAfter
        image_unchanged=$true
        inventory_device_count=1
        target_authorization='NO_IDENTITY_PIN'
        target_partition_status='NOT_TESTED'
        target_read_test='NOT_TESTED'
        usb_backing_device='backend0'
        usb_write_operations=[long]$usbStats.wr_operations
        usb_write_bytes=[long]$usbStats.wr_bytes
        usb_flush_operations=[long]$usbStats.flush_operations
        uefi_code=$firmware.Code
        serial_log=$serial
        qemu_stderr=$errors
        qmp_blockstats=$blockstatsPath
    }
    $result | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $resultPath -Encoding ascii
    Write-Host 'PASS: inventory-only UEFI raw USB image booted; QMP recorded zero backing-device writes and flushes; image SHA-256 was unchanged.'
} finally {
    $client.Dispose()
    if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
    $process.WaitForExit()
}
