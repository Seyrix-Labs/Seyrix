param([string]$Iso='',[ValidateSet('Info','Debug')][string]$LogLevel='Info')
$ErrorActionPreference='Stop'
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$python=Find-Tool 'python3' 'SEYRIX_PYTHON'
$qemu=Get-Qemu
$root=Join-Path $script:Build 'verification/usb-storage-physical-preflight-qemu'
New-Item -ItemType Directory -Path $root -Force | Out-Null

# Every media object used here is created under a new test directory as a
# single-link regular file. This profile has no target pin, so QEMU inventory
# is expected to stop before any target-specific READ command.
& "$PSScriptRoot/../scripts/Build.ps1" -UsbStoragePhysicalPreflight -BootCheckpoint 0 -LogLevel $LogLevel
if (!$?) { throw 'The isolated inventory-only physical preflight image did not build.' }
$buildRoot=Join-Path $script:Build 'usb-storage-physical-preflight'
if (!$Iso) { $Iso=Join-Path $buildRoot 'seyrix-usb-physical-preflight.iso' }
if (!(Test-Path -LiteralPath $Iso -PathType Leaf)) { throw "Missing preflight ISO: $Iso" }
$marker=Get-Content -LiteralPath (Join-Path $buildRoot 'physical-preflight-build.json') -Raw | ConvertFrom-Json
if (!$marker.read_only_physical_preflight -or $marker.expected_vpd83_identifier -or $marker.expected_usb_vid -or $marker.expected_usb_pid -or
    $marker.expected_inquiry_vendor -or $marker.expected_inquiry_product -or $marker.expected_inquiry_revision -or
    $marker.contains_writer -or $marker.contains_block_registry -or $marker.contains_filesystem -or
    $marker.physical_write_authorization -or $marker.linked_symbol_audit.status -cne 'PASS') {
    throw 'QEMU validation requires the isolated inventory-only image and its passing linked-symbol audit.'
}
& "$PSScriptRoot/UsbStoragePhysicalPreflightHost.ps1"
if (!$?) { throw 'USB preflight host checks failed before QEMU execution.' }

function Get-QmpPort {
    $listener=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    $listener.Start(); try { return [int]$listener.LocalEndpoint.Port } finally { $listener.Stop() }
}
function Get-SerialText([string]$path) {
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return '' }
    $value=Get-Content -LiteralPath $path -Raw
    if ($null -eq $value) { return '' }
    return [string]$value
}
function Send-Qmp($session,$message) {
    $session.writer.WriteLine(($message | ConvertTo-Json -Depth 16 -Compress))
    do {
        $line=$session.reader.ReadLine()
        if ($null -eq $line) { throw 'QMP closed the connection.' }
        $reply=$line | ConvertFrom-Json
        if ($reply.PSObject.Properties.Name -contains 'event') { $session.events+=,$reply; continue }
    } while (!($reply.PSObject.Properties.Name -contains 'return') -and !($reply.PSObject.Properties.Name -contains 'error'))
    if ($reply.PSObject.Properties.Name -contains 'error') { throw ($reply.error | ConvertTo-Json -Depth 12) }
    return $reply
}
function Await-Serial([string]$path,[string]$expected,$process,[int]$seconds=90) {
    $until=[DateTime]::UtcNow.AddSeconds($seconds)
    do {
        $text=Get-SerialText $path
        if ($text -match 'PANIC|Unhandled kernel exception|Page fault') { throw "QEMU kernel failed before '$expected': $text" }
        if ($text.Contains($expected)) { return $text }
        $process.Refresh()
        if ($process.HasExited) { throw "QEMU exited before '$expected': $text" }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $until)
    throw "Timed out waiting for '$expected' in $path."
}
function New-Fixture([string]$directory,[int]$sector,[string]$layout) {
    $json=& $python "$PSScriptRoot/usb_preflight_qemu_fixture.py" create --directory $directory --sector $sector --layout $layout
    if ($LASTEXITCODE -ne 0) { throw "Could not create disposable QEMU image: $directory" }
    return ($json | ConvertFrom-Json)
}
function Start-PreflightQemu([string]$name,[object[]]$devices,[switch]$RemoveFirst,[switch]$ReadError) {
    $caseDir=Join-Path $root ($name+'-'+[guid]::NewGuid().ToString('N'))
    $null=New-Item -ItemType Directory -Path $caseDir -Force
    $serial=Join-Path $caseDir 'serial.log'; $errors=Join-Path $caseDir 'qemu.log'
    $port=Get-QmpPort
    $arguments=@('-machine','q35,i8042=off','-accel','tcg','-m','256M','-smp','1','-display','none','-monitor','none','-no-reboot','-no-shutdown',
        '-serial',('file:{0}' -f $serial),'-qmp',"tcp:127.0.0.1:${port},server=on,wait=off",'-cdrom',$Iso,'-boot','d','-device','qemu-xhci,id=xhci')
    $manifests=@()
    for ($index=0;$index -lt $devices.Count;++$index) {
        $device=$devices[$index]
        $fixture=New-Fixture (Join-Path $caseDir ("media-{0}" -f $index)) $device.sector $device.layout
        $manifests+=,$fixture
        $backend="backend$index"; $usb="usb$index"; $devicePort=[string]($index+1)
        if ($ReadError -and $index -eq 0) {
            $arguments+=('-drive',('if=none,id={0},format=raw,file.driver=blkdebug,file.image.driver=file,file.image.filename="{1}",file.inject-error.0.event=read_aio,file.inject-error.0.errno=5,file.inject-error.0.once=on,readonly=on,rerror=report' -f $backend,$fixture.path))
        } else {
            $arguments+=('-drive',('if=none,id={0},format=raw,readonly=on,rerror=report,file="{1}"' -f $backend,$fixture.path))
        }
        $usbArgs='id={0},drive={1},bus=xhci.0,port={2},logical_block_size={3},physical_block_size={3}' -f $usb,$backend,$devicePort,$device.sector
        if ($device.serial) { $usbArgs+=',serial='+$device.serial }
        $arguments+=@('-device',('usb-storage,'+$usbArgs))
    }
    $arguments+=@('-device',('usb-kbd,bus=xhci.0,port={0}' -f ($devices.Count+1)))
    $launch=@{FilePath=$qemu;ArgumentList=$arguments;RedirectStandardError=$errors;PassThru=$true;WorkingDirectory=$root}
    if ($IsWindows) { $launch.WindowStyle='Hidden' }
    $process=Start-Process @launch
    $client=[Net.Sockets.TcpClient]::new()
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        while (!$client.Connected) {
            try { $client.Connect('127.0.0.1',$port) }
            catch { if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) { throw "QMP connection failed: $(Get-Content -LiteralPath $errors -Raw)" }; Start-Sleep -Milliseconds 100 }
        }
        $stream=$client.GetStream(); $stream.ReadTimeout=10000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
        $session=@{client=$client;reader=$reader;writer=$writer;events=@()}
        $null=$reader.ReadLine()
        $null=Send-Qmp $session @{execute='qmp_capabilities'}
        $preRemovalStats=$null
        if ($RemoveFirst) {
            $null=Await-Serial $serial 'USB preflight: storage retained for read-only inventory' $process
            $preRemovalStats=(Send-Qmp $session @{execute='query-blockstats'}).return
            $preRemovalStats | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath (Join-Path $caseDir 'pre-removal-blockstats.json') -Encoding ascii
            $attached=@($preRemovalStats | Where-Object { $_.device -ceq 'backend0' })
            if ($attached.Count -ne 1 -or $null -eq $attached[0].stats.flush_operations -or
                $attached[0].stats.wr_operations -ne 0 -or $attached[0].stats.wr_bytes -ne 0 -or $attached[0].stats.flush_operations -ne 0) {
                throw 'QMP did not prove zero writes/flushes on the USB image before the removal scenario.'
            }
            $null=Send-Qmp $session @{execute='device_del';arguments=@{id='usb0'}}
        }
        $text=Await-Serial $serial 'USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE' $process
        if (!$text.Contains(('USB_PREFLIGHT_DEVICE_COUNT='+$devices.Count)) -and !$RemoveFirst) {
            throw "QEMU inventoried an unexpected device count for '$name': $text"
        }
        if ($text -notmatch 'USB_PREFLIGHT_PARTITION_STATUS=NOT_TESTED|USB_PREFLIGHT_READ_TEST=NOT_TESTED') {
            throw "Inventory-only mode unexpectedly performed target-specific inspection in '$name'."
        }
        $diagnosticMarkers=@('USB_PREFLIGHT_TARGET_AUTHORIZATION=NO_IDENTITY_PIN; CANDIDATE_STATUS_DOES_NOT_IDENTIFY_THE_PHYSICAL_DISK')
        if (!$RemoveFirst) {
            $diagnosticMarkers+=@('USB_PREFLIGHT_STORAGE_INTERFACE_CLASS=8','USB_PREFLIGHT_STORAGE_INTERFACE_SUBCLASS=6',
                'USB_PREFLIGHT_STORAGE_INTERFACE_PROTOCOL=80','USB_PREFLIGHT_STORAGE_TRANSPORT=USB_MASS_STORAGE_BULK_ONLY_TRANSPORT')
        }
        foreach ($marker in $diagnosticMarkers) {
            if (!$text.Contains($marker)) { throw "Preflight diagnostic marker '$marker' missing in '$name'." }
        }
        if (!$RemoveFirst -and $text -notmatch 'USB_PREFLIGHT_VPD83_LU_IDENTIFIER_STATUS=(MISSING|NO_LU_DESIGNATOR)') {
            throw "VPD 0x83 was not reported as missing or lacking a usable LU designator in '$name'."
        }
        if ($text -match 'USB_PREFLIGHT_READ_TEST=(PASS|FAIL)') { throw "Unpinned device received target-specific reads in '$name'." }
        $stats=(Send-Qmp $session @{execute='query-blockstats'}).return
        $stats | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath (Join-Path $caseDir 'blockstats.json') -Encoding ascii
        foreach ($index in 0..($devices.Count-1)) {
            $backendStats=@($stats | Where-Object { $_.device -ceq ("backend{0}" -f $index) })
            if ($backendStats.Count -eq 0 -and $RemoveFirst -and $index -eq 0 -and $preRemovalStats) { continue }
            if ($backendStats.Count -ne 1) { throw "QMP omitted USB backing device backend$index for '$name'." }
            $s=$backendStats[0].stats
            if ($null -eq $s.flush_operations -or $s.wr_operations -ne 0 -or $s.wr_bytes -ne 0 -or $s.flush_operations -ne 0) {
                throw "QMP observed a write/flush or omitted flush accounting in '$name': $($s | ConvertTo-Json -Compress)"
            }
        }
        foreach ($fixture in $manifests) {
            $manifestPath=Join-Path (Split-Path -Parent $fixture.path) 'fixture.json'
            $verify=& $python "$PSScriptRoot/usb_preflight_qemu_fixture.py" verify --manifest $manifestPath | ConvertFrom-Json
            if ($LASTEXITCODE -ne 0 -or !$verify.whole_image_unchanged) { throw "Whole-image SHA-256 changed for '$($fixture.path)'." }
        }
        foreach ($device in $devices) {
            if (!$RemoveFirst -and $device.serial -and !$text.Contains("USB_PREFLIGHT_USB_SERIAL=$($device.serial)")) {
                throw "QEMU serial inventory omitted device serial '$($device.serial)' in '$name'."
            }
        }
        $status=[ordered]@{scenario=$name;status='PASS';device_count=$devices.Count;target_reads='NOT_TESTED_IDENTITY_UNSUFFICIENT';usb_write_operations=0;usb_write_bytes=0;usb_flush_operations=0;whole_image_sha256_unchanged=$true;serial_log=$serial;blockstats=(Join-Path $caseDir 'blockstats.json')}
        $status | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $caseDir 'result.json') -Encoding ascii
        return @{process=$process;session=$session;case_dir=$caseDir;result=$status;serial_text=$text;manifests=$manifests}
    } catch {
        $client.Dispose()
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.WaitForExit()
        throw
    }
}
function Invoke-Case([string]$name,[object[]]$devices,[switch]$RemoveFirst,[switch]$ReadError) {
    $run=Start-PreflightQemu $name $devices -RemoveFirst:$RemoveFirst -ReadError:$ReadError
    try {
        Write-Host "PASS: QEMU $name; zero writes/flushes, whole-image hashes unchanged, target reads NOT_TESTED without unique identity."
        return $run.result
    } finally {
        $run.session.client.Dispose()
        if (!$run.process.HasExited) { Stop-Process -Id $run.process.Id -Force }
        $run.process.WaitForExit()
    }
}
function Invoke-UaspCase {
    $name='unsupported-uasp'
    $caseDir=Join-Path $root ($name+'-'+[guid]::NewGuid().ToString('N'))
    $null=New-Item -ItemType Directory -Path $caseDir -Force
    $fixture=New-Fixture (Join-Path $caseDir 'media') 512 'blank'
    $serial=Join-Path $caseDir 'serial.log'; $errors=Join-Path $caseDir 'qemu.log'
    $port=Get-QmpPort
    $arguments=@('-machine','q35,i8042=off','-accel','tcg','-m','256M','-smp','1','-display','none','-monitor','none','-no-reboot','-no-shutdown',
        '-serial',('file:{0}' -f $serial),'-qmp',"tcp:127.0.0.1:${port},server=on,wait=off",'-cdrom',$Iso,'-boot','d','-device','qemu-xhci,id=xhci',
        '-drive',('if=none,id=uasdisk,format=raw,readonly=on,rerror=report,file="{0}"' -f $fixture.path),
        '-device','usb-uas,id=uas,bus=xhci.0,port=2','-device','scsi-hd,drive=uasdisk,bus=uas.0,scsi-id=0',
        '-device','usb-kbd,id=keys,bus=xhci.0,port=1')
    $launch=@{FilePath=$qemu;ArgumentList=$arguments;RedirectStandardError=$errors;PassThru=$true;WorkingDirectory=$root}
    if ($IsWindows) { $launch.WindowStyle='Hidden' }
    $process=Start-Process @launch
    $client=[Net.Sockets.TcpClient]::new()
    try {
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        while (!$client.Connected) {
            try { $client.Connect('127.0.0.1',$port) }
            catch { if ([DateTime]::UtcNow -gt $deadline -or $process.HasExited) { throw "UASP QMP connection failed: $(Get-Content -LiteralPath $errors -Raw)" }; Start-Sleep -Milliseconds 100 }
        }
        $stream=$client.GetStream(); $stream.ReadTimeout=10000
        $reader=[IO.StreamReader]::new($stream); $writer=[IO.StreamWriter]::new($stream); $writer.AutoFlush=$true
        $session=@{client=$client;reader=$reader;writer=$writer;events=@()}
        $null=$reader.ReadLine(); $null=Send-Qmp $session @{execute='qmp_capabilities'}
        $text=Await-Serial $serial 'USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE' $process
        foreach ($marker in @('USB_STORAGE_UASP=UNSUPPORTED; BOT protocol 0x50 is required; no storage transport was submitted.',
            'USB_PREFLIGHT_DEVICE_COUNT=0','USB_PREFLIGHT_READ_TEST=NOT_TESTED','USB_PREFLIGHT_FINAL_RESULT=INCONCLUSIVE')) {
            if (!$text.Contains($marker)) { throw "UASP rejection marker '$marker' missing in QEMU serial output." }
        }
        if ($text -notmatch 'USB: device rejected, VID 0x[0-9a-f]{4}: uasp protocol 0x62 unsupported bot protocol 0x50 required\.' -or
            [regex]::Matches($text,'(?m)^USB: device rejected, VID ').Count -ne 1 -or
            $text.Contains('USB: device rejected; shell continues.') -or $text.Contains('USB_SCSI_DISCOVERY_STAGE=')) {
            throw 'UASP case did not emit exactly one concise VID/reason warning or unexpectedly entered BOT/SCSI discovery.'
        }
        if ($LogLevel -eq 'Debug') {
            foreach ($marker in @('USB_ENUM_REJECT=YES','USB_ENUM_REJECT_STAGE=INTERFACE_SELECTION',
                'USB_ENUM_REJECT_REASON=UASP_PROTOCOL_0X62_UNSUPPORTED_BOT_PROTOCOL_0X50_REQUIRED',
                'USB_ENUM_REJECT_INTERFACE_CLASS=0x0000000000000008','USB_ENUM_REJECT_INTERFACE_SUBCLASS=0x0000000000000006',
                'USB_ENUM_REJECT_INTERFACE_PROTOCOL=0x0000000000000062','USB_ENUM_REJECT_INTERFACE_CLASS_SUBCLASS_PROTOCOL=0x0000000000080662')) {
                if (!$text.Contains($marker)) { throw "DEBUG serial diagnostic '$marker' missing in UASP case." }
            }
            if ($text -notmatch 'USB_ENUM_REJECT_VID=0x[0-9a-f]{16}' -or $text -notmatch 'USB_ENUM_REJECT_PID=0x[0-9a-f]{16}' -or
                [regex]::Matches($text,'USB_ENUM_REJECT=YES').Count -ne 1) {
                throw 'DEBUG serial output did not identify exactly one rejected USB device.'
            }
        } elseif ($text.Contains('USB_ENUM_REJECT_')) {
            throw 'Default INFO serial output exposed detailed USB enumeration diagnostics.'
        }
        $stats=(Send-Qmp $session @{execute='query-blockstats'}).return
        $stats | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath (Join-Path $caseDir 'blockstats.json') -Encoding ascii
        $backend=@($stats | Where-Object { $_.device -ceq 'uasdisk' })
        if ($backend.Count -ne 1) { throw 'QMP omitted the UASP fixture backing node.' }
        foreach ($entry in @($backend[0],$backend[0].parent)) {
            if ($null -eq $entry.stats.flush_operations -or $entry.stats.rd_operations -ne 0 -or $entry.stats.wr_operations -ne 0 -or
                $entry.stats.rd_bytes -ne 0 -or $entry.stats.wr_bytes -ne 0 -or $entry.stats.flush_operations -ne 0) {
                throw "UASP rejection submitted a storage operation: $($entry.stats | ConvertTo-Json -Compress)"
            }
        }
        $manifestPath=Join-Path (Split-Path -Parent $fixture.path) 'fixture.json'
        $verify=& $python "$PSScriptRoot/usb_preflight_qemu_fixture.py" verify --manifest $manifestPath | ConvertFrom-Json
        if ($LASTEXITCODE -ne 0 -or !$verify.whole_image_unchanged) { throw 'UASP fixture image hash changed.' }
        $result=[ordered]@{scenario=$name;status='PASS';interface_class=8;interface_subclass=6;interface_protocol=0x62;
            rejected_device_vid_pid='captured';reason='UASP unsupported; BOT required';bot_commands=0;read_operations=0;write_operations=0;flush_operations=0;
            whole_image_sha256_unchanged=$true;serial_log=$serial;blockstats=(Join-Path $caseDir 'blockstats.json')}
        $result | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $caseDir 'result.json') -Encoding ascii
        Write-Host "PASS: QEMU UASP interface 08/06/62 rejected with one concise warning at $LogLevel; storage operation counters remain zero."
        return $result
    } catch {
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.WaitForExit()
        throw
    } finally {
        $client.Dispose()
        if (!$process.HasExited) { Stop-Process -Id $process.Id -Force }
        $process.WaitForExit()
    }
}

$cases=@()
$cases+=Invoke-Case '512-mbr' @(@{sector=512;layout='mbr';serial='SAMEBRIDGE'})
$cases+=Invoke-Case '4096-gpt' @(@{sector=4096;layout='gpt';serial='SAMEBRIDGE'})
$cases+=Invoke-Case 'invalid-gpt-metadata' @(@{sector=512;layout='gpt-bad-crc';serial='BADCRC'})
$cases+=Invoke-Case 'invalid-mbr-overlap' @(@{sector=512;layout='mbr-overlap';serial='OVERLAP'})
$cases+=Invoke-Case 'capacity-mismatch' @(@{sector=512;layout='blank';serial='SMALLCAP'})
$cases+=Invoke-Case 'duplicate-bridge-serial' @(@{sector=512;layout='mbr';serial='0123456789ABCDEF'},@{sector=512;layout='blank';serial='0123456789ABCDEF'})
$cases+=Invoke-Case 'multiple-devices-including-boot-media-standin' @(@{sector=512;layout='mbr';serial='BOOTMEDIA'},@{sector=4096;layout='gpt';serial='CANDIDATE'},@{sector=512;layout='blank';serial='OTHERUSB'})
$cases+=Invoke-Case 'reordered-enumeration-a' @(@{sector=512;layout='mbr';serial='ORDER-A'},@{sector=4096;layout='gpt';serial='ORDER-B'})
$cases+=Invoke-Case 'reordered-enumeration-b' @(@{sector=4096;layout='gpt';serial='ORDER-B'},@{sector=512;layout='mbr';serial='ORDER-A'})
$cases+=Invoke-Case 'device-removal-no-fallback' @(@{sector=512;layout='mbr';serial='REMOVEME'}) -RemoveFirst
$cases+=Invoke-Case 'read-error-no-identity' @(@{sector=512;layout='mbr';serial='READERROR'}) -ReadError
$cases+=Invoke-Case 'missing-usb-serial-and-unusable-vpd83' @(@{sector=512;layout='blank';serial=''})
$cases+=Invoke-UaspCase

# QEMU's usb-storage accepts only power-of-two logical block sizes. Confirm
# that 520-byte geometry is rejected by the emulator and by the host parser;
# do not coerce it into an apparent 512-byte device.
$unsupportedDir=Join-Path $root ('unsupported-sector-'+[guid]::NewGuid().ToString('N'))
$unsupported=New-Fixture $unsupportedDir 512 'blank'
$unsupportedLog=Join-Path $unsupportedDir 'qemu-invalid-sector.log'
$probeArgs=@('-machine','none','-display','none','-nodefaults','-drive',('if=none,id=bad,format=raw,readonly=on,file="{0}"' -f $unsupported.path),'-device','qemu-xhci,id=xhci','-device','usb-storage,drive=bad,bus=xhci.0,port=1,logical_block_size=520')
$probeOutput=& $qemu @probeArgs 2>&1
if ($LASTEXITCODE -eq 0) { throw 'QEMU unexpectedly accepted unsupported 520-byte USB logical sectors.' }
$null=& $python "$PSScriptRoot/usb_preflight_qemu_fixture.py" verify --manifest (Join-Path $unsupportedDir 'fixture.json') | ConvertFrom-Json
if ($LASTEXITCODE -ne 0) { throw 'Unsupported-sector QEMU probe changed its disposable backing image.' }

$report=[ordered]@{
    status='PASS'
    profile='isolated read-only inventory; no expected VPD83 pin'
    scenarios=$cases
    unsupported_sector_size=@{qemu_520_byte_geometry='REJECTED';host_parser='REJECTED';backing_file_unchanged=$true}
    malformed_or_missing_identifiers='HOST_TESTED_FAIL_CLOSED;QEMU vendor-specific VPD 0x83 is reported as unavailable or ambiguous'
    out_of_range_read_rejection='HOST_TESTED; no out-of-range media command submitted'
    backend_read_error='QEMU_BACKEND_CONFIGURED; not triggered because the candidate is deliberately unconfirmed'
    partition_metadata='QEMU_FIXTURES_ATTACHED_READ_ONLY; parser results are covered by the separate bounded host tests'
    physical_hardware='NOT_TESTED'
}
$report | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $root 'results.json') -Encoding ascii
Write-Host "PASS: USB physical preflight QEMU inventory matrix ($($cases.Count) boots), all disposable backing images unchanged and all QMP write/flush counts zero."
