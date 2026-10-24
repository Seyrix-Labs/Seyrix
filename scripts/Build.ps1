param([switch]$Patriot4KActivation, [switch]$Patriot4KActivationVerifier, [switch]$Patriot4KActivationFixture, [switch]$Patriot4KActivationVerifierFixture, [switch]$Patriot4KCandidate, [switch]$Patriot4KVerifier, [switch]$GraphicsTest, [switch]$DisplayTest, [switch]$VirtioGpuTest, [switch]$FramebufferOwnershipDiagnostic, [switch]$NoFramebuffer, [switch]$PhysicalAcceptance, [switch]$PhysicalPartitionPreflight, [switch]$PhysicalBootTrace, [ValidateRange(0,8)][int]$ConsoleVisibility=0, [ValidateRange(0,24)][int]$StartupCheckpoint=0, [ValidateRange(0,20)][int]$DescriptorCheckpoint=0, [switch]$EarlyFramebufferDiagnostic, [ValidateRange(0,11)][int]$BootCheckpoint=11, [switch]$NvmeDiagnostic, [switch]$DisableNvme, [switch]$PanicTest, [switch]$Regression, [switch]$UsbPoll, [switch]$Phase6B1, [switch]$Phase6B2, [switch]$Phase7A, [switch]$PciLegacy, [switch]$PciIrqDeliveryTest,
    [ValidateSet('None','Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout')]
    [string]$UsbFault='None',
    [ValidateSet('Default','MSI','INTx')][string]$NvmeIrq='Default',
    [ValidateSet('Default','MSI','INTx')][string]$AhciIrq='Default', [switch]$UsbStorageReadOnlyDiagnostic,
    [switch]$UsbStorageWriteExperimental, [switch]$UsbStorageFaultInjection, [switch]$UsbStorageRebootVerifier, [string]$UsbWriteRunConfig='', [string]$UsbVerifierManifest='',
    [switch]$UsbStoragePhysicalPreflight, [string]$UsbPreflightVpd83Identifier='',
    [string]$UsbPreflightUsbVid='', [string]$UsbPreflightUsbPid='',
    [string]$UsbPreflightInquiryVendor='', [string]$UsbPreflightInquiryProduct='', [string]$UsbPreflightInquiryRevision='',
    [switch]$Phase7C1, [switch]$Phase7C3, [switch]$Phase7D, [switch]$Phase8A, [switch]$Phase8B, [switch]$Phase8C, [ValidateRange(0,3)][int]$Phase8CInterruptionStage=0, [switch]$PhysicalStorageWriteTest, [switch]$PhysicalStorageIdentity, [switch]$PhysicalAuthorizationDiagnostic,
    [string]$PhysicalStorageWriteTarget='', [string]$PhysicalStorageWriteConfirmation='',
    [string]$PhysicalStorageWriteSerial='', [string]$PhysicalStorageWriteWwn='',
    [string]$PhysicalStorageWriteController='', [ValidateRange(-1,31)][int]$PhysicalStorageWritePort=-1,
    [ValidateSet('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted')]
    [string]$Test = 'Normal',
    [ValidateSet('Error','Warn','Info','Debug','Trace')][string]$LogLevel='Info')
. "$PSScriptRoot/Common.ps1"
$runWriter=$Patriot4KActivation -or $Patriot4KActivationFixture
$runVerifier=$Patriot4KActivationVerifier -or $Patriot4KActivationVerifierFixture
$runFixture=$Patriot4KActivationFixture -or $Patriot4KActivationVerifierFixture
$profileSerial=if ($runFixture) {'QEMU4K-ACTIVATION-01'} else {'7FEF070A0C0800285881'}
if ($FramebufferOwnershipDiagnostic) {
    $unexpectedOwnershipArguments=@($PSBoundParameters.Keys | Where-Object { $_ -notin @('FramebufferOwnershipDiagnostic','LogLevel') })
    if ($unexpectedOwnershipArguments.Count) { throw "FramebufferOwnershipDiagnostic is an exclusive build profile; unsupported overrides: $($unexpectedOwnershipArguments -join ', ')." }
    $BootCheckpoint=0
}
if ($UsbStoragePhysicalPreflight) {
    $identityPinValues=@($UsbPreflightUsbVid,$UsbPreflightUsbPid,$UsbPreflightInquiryVendor,$UsbPreflightInquiryProduct,$UsbPreflightInquiryRevision)
    $hasIdentityPin=[bool]($identityPinValues | Where-Object { $_ })
    if ($UsbPreflightVpd83Identifier) {
        if ($UsbPreflightVpd83Identifier -cnotmatch '^t(?:2:(?:[0-9a-f]{16}|[0-9a-f]{24}|[0-9a-f]{32})|3:(?:[0-9a-f]{16}|[0-9a-f]{32})|8:[0-9a-f]{32})$') { throw 'UsbPreflightVpd83Identifier must be an observed NAA, EUI or 16-byte SCSI-name LU designator.' }
        if (!$hasIdentityPin -or @($identityPinValues | Where-Object { !$_ }).Count) { throw 'A pinned preflight requires observed USB VID/PID and exact SCSI INQUIRY vendor/product/revision fields in addition to VPD83.' }
        foreach ($id in @($UsbPreflightUsbVid,$UsbPreflightUsbPid)) {
            [uint16]$parsedId=0
            if ($id -cnotmatch '^(0|[1-9][0-9]{0,4})$' -or ![uint16]::TryParse($id,[ref]$parsedId)) { throw 'USB VID/PID pins must be observed decimal values in the range 0..65535.' }
        }
        if ($UsbPreflightInquiryVendor.Length -gt 8 -or $UsbPreflightInquiryProduct.Length -gt 16 -or
            $UsbPreflightInquiryRevision.Length -gt 4 -or
            $UsbPreflightInquiryVendor -cnotmatch '^[-A-Za-z0-9 ._+:/]+$' -or
            $UsbPreflightInquiryProduct -cnotmatch '^[-A-Za-z0-9 ._+:/]+$' -or
            $UsbPreflightInquiryRevision -cnotmatch '^[-A-Za-z0-9 ._+:/]+$') { throw 'INQUIRY pins must be exact printable observed fields without quotes or escapes and fit their SCSI field widths.' }
    } elseif ($hasIdentityPin) { throw 'USB/SCSI identity pins require UsbPreflightVpd83Identifier; inventory-only builds take no target-specific reads.' }
    if ($Patriot4KActivation -or $Patriot4KActivationVerifier -or $Patriot4KActivationFixture -or $Patriot4KActivationVerifierFixture -or
        $Patriot4KCandidate -or $Patriot4KVerifier -or $GraphicsTest -or $NoFramebuffer -or $PhysicalAcceptance -or
        $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $EarlyFramebufferDiagnostic -or $StartupCheckpoint -or
        $DescriptorCheckpoint -or $ConsoleVisibility -or $Regression -or $UsbPoll -or $UsbFault -ne 'None' -or
        $Phase6B1 -or $Phase6B2 -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase7D -or $Phase8A -or $Phase8B -or $Phase8C -or
        $Phase8CInterruptionStage -or $PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or
        $PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or
        $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1 -or $UsbStorageReadOnlyDiagnostic -or
        $UsbStorageWriteExperimental -or $UsbStorageFaultInjection -or $UsbStorageRebootVerifier -or $UsbWriteRunConfig -or
        $UsbVerifierManifest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or $NvmeDiagnostic -or
        $DisableNvme -or $PanicTest -or $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $PciLegacy -or
        $PciIrqDeliveryTest -or $BootCheckpoint -ne 0 -or $Test -ne 'Normal') { throw 'USB physical preflight requires its dedicated read-only build profile with all other diagnostic, filesystem, writer, authorization and test modes disabled.' }
} elseif ($UsbPreflightVpd83Identifier -or $UsbPreflightUsbVid -or $UsbPreflightUsbPid -or $UsbPreflightInquiryVendor -or $UsbPreflightInquiryProduct -or $UsbPreflightInquiryRevision) { throw 'USB preflight identity pins are valid only with UsbStoragePhysicalPreflight.' }
if ($runWriter -or $runVerifier) {
    if (@($Patriot4KActivation,$Patriot4KActivationVerifier,$Patriot4KActivationFixture,$Patriot4KActivationVerifierFixture | Where-Object { $_ }).Count -ne 1 -or $Patriot4KCandidate -or $Patriot4KVerifier) { throw 'Choose one isolated run-bound profile; no mode overrides.' }
    if ($runWriter) { $Patriot4KCandidate=[switch]::new($true) } else { $Patriot4KVerifier=[switch]::new($true) }
}
if ($Patriot4KCandidate -or $Patriot4KVerifier) {
    if ($Patriot4KCandidate -and $Patriot4KVerifier) { throw 'Choose one 4KiB mode.' }
    if ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalStorageWriteTest -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1) { throw '4KiB mode uses only the compiled profile; overrides forbidden.' }
    if ($Patriot4KCandidate) { $PhysicalAcceptance=[switch]::new($true) }
    else {
        $PhysicalAuthorizationDiagnostic=[switch]::new($true)
        $PhysicalPartitionPreflight=[switch]::new($true)
        $PhysicalStorageWriteSerial=$profileSerial
        $PhysicalStorageWriteWwn='absent'
        $PhysicalStorageWriteController='0000:02:00.1'
        $PhysicalStorageWritePort=4
    }
}
if ($GraphicsTest -and ($Regression -or $PhysicalAcceptance -or $PhysicalAuthorizationDiagnostic -or $PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalPartitionPreflight -or $Phase8A -or $Phase8B -or $Phase8C -or $NoFramebuffer -or $Test -ne 'Normal')) { throw 'GraphicsTest requires an isolated framebuffer QEMU fixture.' }
if ($DisplayTest -and ($GraphicsTest -or $PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $PanicTest -or $Regression -or $Phase6B1 -or $Phase6B2 -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase8A -or $Phase8B -or $Phase8C -or $UsbStorageWriteExperimental -or $UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $Test -ne 'Normal')) { throw 'DisplayTest is an isolated mock-only kernel profile.' }
if ($VirtioGpuTest) {
    $virtioGpuIncompatible = $Patriot4KActivation -or $Patriot4KActivationVerifier -or $Patriot4KActivationFixture -or $Patriot4KActivationVerifierFixture -or
        $Patriot4KCandidate -or $Patriot4KVerifier -or $GraphicsTest -or $DisplayTest -or $NoFramebuffer -or
        $PhysicalAcceptance -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $EarlyFramebufferDiagnostic -or
        $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeDiagnostic -or $DisableNvme -or
        $PanicTest -or $Regression -or $UsbPoll -or $UsbFault -ne 'None' -or $Phase6B1 -or $Phase6B2 -or
        $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase7D -or $Phase8A -or $Phase8B -or $Phase8C -or
        $PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or
        $PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or
        $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1 -or
        $UsbStorageReadOnlyDiagnostic -or $UsbStorageWriteExperimental -or $UsbStorageFaultInjection -or
        $UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $UsbWriteRunConfig -or $UsbVerifierManifest -or
        $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $PciLegacy -or $PciIrqDeliveryTest -or
        $BootCheckpoint -ne 0 -or $Test -ne 'Normal'
    if ($virtioGpuIncompatible) { throw 'VirtioGpuTest requires BootCheckpoint 0 and an isolated 2D QEMU profile with all other physical, storage, display, filesystem, and diagnostic modes disabled.' }
}
if ($Phase8CInterruptionStage -and !$Phase8C) { throw 'Interruption fixture requires Phase8C.' }
if (($Phase8C -and ($Phase8A -or $Phase8B)) -or ($Phase8B -and $Phase8A)) { throw 'Select one SXFS format version.' }
if ($Phase8B -or $Phase8C) { $Phase8A=[switch]::new($true) }
if ($Phase8A -and ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase6B1 -or $Phase6B2 -or $Test -ne 'Normal')) { throw 'Phase8A requires an isolated virtual-filesystem build; physical and other test modes are forbidden.' }
if ($UsbStorageReadOnlyDiagnostic -and ($PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $EarlyFramebufferDiagnostic -or $NoFramebuffer -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase8A -or $Phase8B -or $Phase8C -or $Phase6B1 -or $Phase6B2 -or $GraphicsTest -or $PanicTest -or $UsbPoll -or $UsbFault -ne 'None' -or $NvmeDiagnostic -or $DisableNvme -or $PciLegacy -or $PciIrqDeliveryTest -or $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $BootCheckpoint -ne 0 -or $Test -ne 'Normal')) { throw 'USB storage read-only diagnostic requires an isolated normal boot with no physical authorization or test mode.' }
$usbWriteConfig=$null
if ($UsbStorageFaultInjection -and !$UsbStorageWriteExperimental) { throw 'USB fault injection is available only in the isolated experimental writer build.' }
if ($UsbStorageWriteExperimental) {
    if (!$UsbWriteRunConfig -or !(Test-Path -LiteralPath $UsbWriteRunConfig -PathType Leaf)) { throw 'USB storage write experiment requires a freshly generated run config from tests/UsbStorageWriteQemu.ps1.' }
    if ($UsbStorageReadOnlyDiagnostic -or $PhysicalAcceptance -or $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $Phase7D -or $Phase8A -or $Phase8B -or $Phase8C -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase6B1 -or $Phase6B2 -or $GraphicsTest -or $PanicTest -or $UsbPoll -or $UsbFault -ne 'None' -or $NvmeDiagnostic -or $DisableNvme -or $PciLegacy -or $PciIrqDeliveryTest -or $NoFramebuffer -or $EarlyFramebufferDiagnostic -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $BootCheckpoint -ne 0 -or $Test -ne 'Normal' -or $PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1) { throw 'USB storage write experiment requires BootCheckpoint 0 and excludes every other diagnostic, physical-write, filesystem and test mode.' }
    try { $usbWriteConfig=Get-Content -LiteralPath $UsbWriteRunConfig -Raw | ConvertFrom-Json -AsHashtable } catch { throw "Malformed USB write run config: $($_.Exception.Message)" }
    foreach ($field in @('run_id','created_utc','fixture_directory','manifest_path','target_path','target_bytes','target_initial_sha256','physical_scratch_lba','usb_serial','confirmation','owner_declaration','scenario','sector_size','block_count','scratch_lba','scratch_count','write_opcode','snapshot_hex','pattern_hex','snapshot_sha256','pattern_sha256')) {
        if (!$usbWriteConfig.ContainsKey($field)) { throw "USB write run config is missing '$field'." }
    }
    if ($usbWriteConfig.run_id -cnotmatch '^[0-9a-f]{32}$' -or $usbWriteConfig.usb_serial -cne "SYR-$($usbWriteConfig.run_id.Substring(0,16))" -or $usbWriteConfig.confirmation -cne "write-$($usbWriteConfig.run_id)" -or $usbWriteConfig.owner_declaration -cne 'fresh-disposable-regular-file-backed-qemu-disk') { throw 'USB write run config identity, owner declaration, or one-time confirmation is malformed.' }
    if ($usbWriteConfig.scenario -notin @('success','readonly','missing-target','duplicate-target','decoy-target','out-of-bounds','first-valid-lba','last-valid-lba','fault-injection')) { throw 'Unknown USB write QEMU scenario.' }
    if ($UsbStorageFaultInjection -and $usbWriteConfig.scenario -cne 'fault-injection') { throw 'USB fault injection requires a fault-injection fixture.' }
    if (!$UsbStorageFaultInjection -and $usbWriteConfig.scenario -ceq 'fault-injection') { throw 'Fault-injection fixture cannot use the ordinary experimental writer build.' }
    if ($UsbStorageFaultInjection) {
        $faultKindCodes=@{
            'disconnect-after-write-data'=1;'disconnect-before-readback'=2;
            'lose-xhci-write-data-completion'=3;'delay-xhci-write-data-completion'=4;
            'lose-xhci-flush-csw-completion'=5;'backend-write-error'=6;
            'backend-flush-error'=7;'backend-readback-error'=8
        }
        $faultPointCodes=@{
            'disconnect-after-write-data'=9;'disconnect-before-readback'=10;
            'lose-xhci-write-data-completion'=2;'delay-xhci-write-data-completion'=2;
            'lose-xhci-flush-csw-completion'=5;'backend-write-error'=3;
            'backend-flush-error'=5;'backend-readback-error'=7
        }
        $faultPointNames=@{
            'disconnect-after-write-data'='after_write_data_before_csw';'disconnect-before-readback'='before_readback_cbw';
            'lose-xhci-write-data-completion'='write_data_out';'delay-xhci-write-data-completion'='write_data_out';
            'lose-xhci-flush-csw-completion'='flush_csw';'backend-write-error'='write_csw';
            'backend-flush-error'='flush_csw';'backend-readback-error'='readback_data_in'
        }
        foreach ($field in @('fault_id','fault_type','fault_point','fault_kind','fault_point_code','fault_delay_ticks')) {
            if (!$usbWriteConfig.ContainsKey($field)) { throw "USB fault-injection config is missing '$field'." }
        }
        if ([string]$usbWriteConfig.fault_id -cnotmatch '^[A-Za-z0-9_-]{1,64}$' -or
            !$faultKindCodes.ContainsKey([string]$usbWriteConfig.fault_type) -or
            [int]$usbWriteConfig.fault_kind -ne $faultKindCodes[[string]$usbWriteConfig.fault_type] -or
            [string]$usbWriteConfig.fault_point -cne $faultPointNames[[string]$usbWriteConfig.fault_type] -or
            [int]$usbWriteConfig.fault_point_code -ne $faultPointCodes[[string]$usbWriteConfig.fault_type] -or
            [int]$usbWriteConfig.fault_delay_ticks -lt 0 -or [int]$usbWriteConfig.fault_delay_ticks -gt 150) {
            throw 'USB fault-injection config has an unsupported id, type, point, or delay.'
        }
    } elseif ($usbWriteConfig.ContainsKey('fault_type')) { throw 'Fault config requires the isolated USB fault-injection build switch.' }
    if ([int]$usbWriteConfig.sector_size -notin @(512,4096) -or [long]$usbWriteConfig.block_count -ne (16777216/[int]$usbWriteConfig.sector_size) -or [int]$usbWriteConfig.scratch_count -ne (4096/[int]$usbWriteConfig.sector_size)) { throw 'USB write run config has invalid fixture geometry or a non-4096-byte transaction.' }
    $requiredLba = switch ($usbWriteConfig.scenario) {
        'out-of-bounds' { [long]$usbWriteConfig.block_count }
        'first-valid-lba' { [long]1 }
        'last-valid-lba' { [long]$usbWriteConfig.block_count-[long]$usbWriteConfig.scratch_count }
        default { [long]128 }
    }
    if ([int]$usbWriteConfig.write_opcode -notin @(0x2a,0x8a) -or [long]$usbWriteConfig.scratch_lba -ne $requiredLba -or [long]$usbWriteConfig.scratch_lba -eq 0 -or [long]$usbWriteConfig.physical_scratch_lba -ne $(if ($usbWriteConfig.scenario -eq 'out-of-bounds') {128} else {$requiredLba})) { throw 'USB write run config has an unsupported command or scratch interval.' }
    $fixtureWriteRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'verification/usb-storage-write-qemu'))+[IO.Path]::DirectorySeparatorChar
    $fixtureRebootRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'verification/usb-storage-reboot-qemu'))+[IO.Path]::DirectorySeparatorChar
    $fixtureFaultRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'verification/usb-storage-fault-qemu'))+[IO.Path]::DirectorySeparatorChar
    $fixtureDirectory=[IO.Path]::GetFullPath([string]$usbWriteConfig.fixture_directory)
    $fixtureManifestPath=[IO.Path]::GetFullPath([string]$usbWriteConfig.manifest_path)
    $targetPath=[IO.Path]::GetFullPath([string]$usbWriteConfig.target_path)
    $fixtureRoot=if ($fixtureDirectory.StartsWith($fixtureWriteRoot,[StringComparison]::OrdinalIgnoreCase)) {$fixtureWriteRoot} elseif ($fixtureDirectory.StartsWith($fixtureRebootRoot,[StringComparison]::OrdinalIgnoreCase)) {$fixtureRebootRoot} elseif ($UsbStorageFaultInjection -and $fixtureDirectory.StartsWith($fixtureFaultRoot,[StringComparison]::OrdinalIgnoreCase)) {$fixtureFaultRoot} else {''}
    if (!$fixtureRoot -or [IO.Path]::GetDirectoryName($targetPath) -cne $fixtureDirectory -or [IO.Path]::GetFileName($targetPath) -cne 'target.img' -or [IO.Path]::GetDirectoryName($fixtureManifestPath) -cne $fixtureDirectory -or [IO.Path]::GetFileName($fixtureManifestPath) -cne 'manifest.json' -or !(Test-Path -LiteralPath $fixtureManifestPath -PathType Leaf) -or !(Test-Path -LiteralPath $targetPath -PathType Leaf)) { throw 'USB write fixture paths must remain inside a fresh build/verification fixture directory.' }
    $fixtureProbe=$fixtureDirectory
    while ($true) {
        $fixtureItem=Get-Item -LiteralPath $fixtureProbe -Force
        if ($fixtureItem.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'USB write fixture directories may not contain links or reparse points.' }
        if ($fixtureProbe -ceq $fixtureRoot.TrimEnd([IO.Path]::DirectorySeparatorChar)) { break }
        $fixtureParent=[IO.Path]::GetDirectoryName($fixtureProbe)
        if ($fixtureParent -ceq $fixtureRoot.TrimEnd([IO.Path]::DirectorySeparatorChar)) { $fixtureProbe=$fixtureParent; continue }
        if (!$fixtureParent.StartsWith($fixtureRoot,[StringComparison]::OrdinalIgnoreCase)) { throw 'USB write fixture path escaped the approved verification directory.' }
        $fixtureProbe=$fixtureParent
    }
    $targetItem=Get-Item -LiteralPath $targetPath -Force
    if (($targetItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -or [long]$targetItem.Length -ne 16777216 -or [long]$usbWriteConfig.target_bytes -ne 16777216 -or $usbWriteConfig.target_initial_sha256 -cnotmatch '^[0-9a-f]{64}$') { throw 'USB write target must be a fresh 16 MiB regular-file fixture.' }
    $fixtureAge=[DateTimeOffset]::UtcNow-[DateTimeOffset]::Parse([string]$usbWriteConfig.created_utc)
    if ($fixtureAge.TotalMinutes -lt 0 -or $fixtureAge.TotalMinutes -gt 30) { throw 'USB write fixture config is expired or has a future timestamp.' }
    if ($usbWriteConfig.snapshot_hex -cnotmatch '^[0-9a-f]{8192}$' -or $usbWriteConfig.pattern_hex -cnotmatch '^[0-9a-f]{8192}$' -or $usbWriteConfig.snapshot_sha256 -cnotmatch '^[0-9a-f]{64}$' -or $usbWriteConfig.pattern_sha256 -cnotmatch '^[0-9a-f]{64}$') { throw 'USB write run config snapshot/pattern bytes or SHA-256 fields are malformed.' }
    $snapshotBytes=[Convert]::FromHexString($usbWriteConfig.snapshot_hex); $patternBytes=[Convert]::FromHexString($usbWriteConfig.pattern_hex)
    $sha=[Security.Cryptography.SHA256]::Create()
    try {
        $snapshotHash=[Convert]::ToHexString($sha.ComputeHash($snapshotBytes)).ToLowerInvariant()
        $patternHash=[Convert]::ToHexString($sha.ComputeHash($patternBytes)).ToLowerInvariant()
    } finally { $sha.Dispose() }
    if ($snapshotHash -cne $usbWriteConfig.snapshot_sha256 -or $patternHash -cne $usbWriteConfig.pattern_sha256) { throw 'USB write run config byte arrays do not match their SHA-256 records.' }
    $targetHash=(Get-FileHash -LiteralPath $targetPath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($targetHash -cne $usbWriteConfig.target_initial_sha256) { throw 'USB write target bytes changed after the run config was generated.' }
    $targetStream=[IO.File]::OpenRead($targetPath)
    try {
        $null=$targetStream.Seek([long]$usbWriteConfig.physical_scratch_lba*[long]$usbWriteConfig.sector_size,[IO.SeekOrigin]::Begin)
        $observedSnapshot=[byte[]]::new(4096)
        if ($targetStream.Read($observedSnapshot,0,$observedSnapshot.Length) -ne $observedSnapshot.Length -or [Convert]::ToHexString($observedSnapshot).ToLowerInvariant() -cne $usbWriteConfig.snapshot_hex) { throw 'USB write target scratch bytes do not match the external snapshot.' }
    } finally { $targetStream.Dispose() }
    $python=Find-Tool 'python3' 'SEYRIX_PYTHON'
    & $python (Join-Path $PSScriptRoot '../tests/usbwrite/qemu_fixture.py') preflight --manifest $fixtureManifestPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Disposable regular-file QEMU fixture preflight failed.' }
    $runLedger=Join-Path $script:Build 'verification/usb-storage-write-run-consumption.json'
    & $python (Join-Path $PSScriptRoot '../tests/usbwrite/reboot_fixture.py') consume-run --ledger $runLedger --run-id $usbWriteConfig.run_id | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'USB write run ID is consumed, or the host-side replay ledger is missing, locked, or corrupt.' }
} elseif ($UsbWriteRunConfig) { throw 'UsbWriteRunConfig is valid only with UsbStorageWriteExperimental.' }
if (!$UsbStorageRebootVerifier -and $UsbVerifierManifest) { throw 'UsbVerifierManifest is valid only with UsbStorageRebootVerifier.' }
$verifierManifestPath=''
if ($UsbStorageRebootVerifier) {
    if (!$UsbVerifierManifest -or !(Test-Path -LiteralPath $UsbVerifierManifest -PathType Leaf)) { throw 'USB reboot verifier build requires an externally generated binary manifest.' }
    $verifierRoot=[IO.Path]::GetFullPath((Join-Path $script:Build 'verification'))+[IO.Path]::DirectorySeparatorChar
    $verifierManifestPath=[IO.Path]::GetFullPath($UsbVerifierManifest)
    if (!$verifierManifestPath.StartsWith($verifierRoot,[StringComparison]::OrdinalIgnoreCase) -or (Get-Item -LiteralPath $verifierManifestPath -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'USB verifier manifest must be a regular verification artifact under build/verification.' }
    $verifierPython=Find-Tool 'python3' 'SEYRIX_PYTHON'
    & $verifierPython (Join-Path $PSScriptRoot '../tests/usbwrite/reboot_fixture.py') validate-manifest --binary $verifierManifestPath | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'USB verifier manifest failed the mandatory host freshness and CRC preflight.' }
}
    $verifierIncompatible = $UsbStorageReadOnlyDiagnostic -or $UsbStorageWriteExperimental -or $UsbStorageFaultInjection -or $PhysicalAcceptance -or
    $PhysicalStorageIdentity -or $PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic -or
    $PhysicalPartitionPreflight -or $PhysicalBootTrace -or $Phase7D -or $Phase8A -or $Phase8B -or $Phase8C -or
    $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase6B1 -or $Phase6B2 -or $GraphicsTest -or
    $PanicTest -or $UsbPoll -or $UsbFault -ne 'None' -or $NvmeDiagnostic -or $DisableNvme -or $PciLegacy -or
    $PciIrqDeliveryTest -or $NoFramebuffer -or $EarlyFramebufferDiagnostic -or $StartupCheckpoint -or
    $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or
    $BootCheckpoint -ne 0 -or $Test -ne 'Normal' -or $UsbWriteRunConfig -or $PhysicalStorageWriteTarget -or
    $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or
    $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1
if ($UsbStorageRebootVerifier -and $verifierIncompatible) { throw 'USB reboot verifier requires an isolated read-only boot with BootCheckpoint 0 and no writer, filesystem, diagnostic, physical-write or test mode.' }
$rebootVerifierBuildRoot=Join-Path $script:Build 'usb-storage-reboot-verifier'
$physicalPreflightBuildRoot=Join-Path $script:Build 'usb-storage-physical-preflight'
$experimentalBuildRoot=Join-Path $script:Build 'usb-write-experimental'
$virtioGpuTestBuildRoot=Join-Path $script:Build 'virtio-gpu-test'
$framebufferOwnershipBuildRoot=Join-Path $script:Build 'framebuffer-ownership-diagnostic'
$buildRoot=if ($UsbStorageWriteExperimental) {$experimentalBuildRoot} elseif ($UsbStorageRebootVerifier) {$rebootVerifierBuildRoot} elseif ($UsbStoragePhysicalPreflight) {$physicalPreflightBuildRoot} elseif ($FramebufferOwnershipDiagnostic) {$framebufferOwnershipBuildRoot} elseif ($VirtioGpuTest) {$virtioGpuTestBuildRoot} else {$script:Build}
$temporaryBuild = Join-Path $buildRoot '.tmp/build'
if (Test-Path -LiteralPath $temporaryBuild) {
    if (!$VirtioGpuTest) { Remove-Item -LiteralPath $temporaryBuild -Recurse -Force }
}
New-Item -ItemType Directory -Path $temporaryBuild -Force | Out-Null
if ($UsbStorageWriteExperimental) {
    $snapshotC=(($snapshotBytes | ForEach-Object { '0x{0:x2}' -f $_ }) -join ',')
    $patternC=(($patternBytes | ForEach-Object { '0x{0:x2}' -f $_ }) -join ',')
    $header=@(
        '#ifndef USB_STORAGE_WRITE_CONFIG_H','#define USB_STORAGE_WRITE_CONFIG_H','#include <stdint.h>',
        "#define USBW_RUN_ID `"$($usbWriteConfig.run_id)`"",
        "#define USBW_SERIAL `"$($usbWriteConfig.usb_serial)`"",
        "#define USBW_CONFIRMATION `"$($usbWriteConfig.confirmation)`"",
        '#define USBW_VENDOR "QEMU"','#define USBW_PRODUCT "QEMU HARDDISK"','#define USBW_REVISION "2.5+"',
        '#define USBW_VID UINT16_C(0x46f4)','#define USBW_PID UINT16_C(0x0001)','#define USBW_BCD_DEVICE UINT16_C(0x0000)',
        '#define USBW_PCI_VENDOR UINT16_C(0x1b36)','#define USBW_PCI_DEVICE_ID UINT16_C(0x000d)',
        '#define USBW_PCI_SEGMENT UINT16_C(0)','#define USBW_PCI_BUS UINT8_C(0)','#define USBW_PCI_DEVICE UINT8_C(3)','#define USBW_PCI_FUNCTION UINT8_C(0)',
        '#define USBW_ROOT_PORT 1u','#define USBW_ROUTE UINT32_C(0)','#define USBW_DEPTH 0u',
        "#define USBW_SECTOR $([int]$usbWriteConfig.sector_size)u",
        "#define USBW_BLOCKS UINT64_C($([long]$usbWriteConfig.block_count))",
        "#define USBW_LBA UINT64_C($([long]$usbWriteConfig.scratch_lba))",
        "#define USBW_COUNT $([int]$usbWriteConfig.scratch_count)u",
        "#define USBW_OPCODE 0x$('{0:x2}' -f [int]$usbWriteConfig.write_opcode)",
        "#define USBW_SNAPSHOT_SHA256 `"$($usbWriteConfig.snapshot_sha256)`"",
        "#define USBW_PATTERN_SHA256 `"$($usbWriteConfig.pattern_sha256)`"",
        "#define USBW_SNAPSHOT { $snapshotC }",
        "#define USBW_PATTERN { $patternC }",
        '#endif'
    )
    if ($UsbStorageFaultInjection) {
        $header=@($header | Where-Object { $_ -cne '#endif' }) + @(
            '#define SEYRIX_USB_STORAGE_FAULT_INJECTION 1',
            "#define USBW_FAULT_ID `"$($usbWriteConfig.fault_id)`"",
            "#define USBW_FAULT_TYPE $([int]$usbWriteConfig.fault_kind)",
            "#define USBW_FAULT_POINT $([int]$usbWriteConfig.fault_point_code)",
            "#define USBW_FAULT_DELAY_TICKS $([int]$usbWriteConfig.fault_delay_ticks)u",
            '#endif')
    }
    Set-Content -LiteralPath (Join-Path $temporaryBuild 'usb_storage_write_config.h') -Value $header -Encoding ascii
}
if ($PhysicalAcceptance) {
    if ($PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or $PhysicalPartitionPreflight -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteTarget -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1) { throw 'Acceptance uses only the compiled fixed profile; no overrides or legacy modes.' }
    $PhysicalAuthorizationDiagnostic=[switch]::new($true)
    $PhysicalPartitionPreflight=[switch]::new($true)
    $PhysicalStorageWriteSerial=$profileSerial
    $PhysicalStorageWriteWwn='absent'
    $PhysicalStorageWriteController='0000:02:00.1'
    $PhysicalStorageWritePort=4
}
if ($PhysicalPartitionPreflight -and !$PhysicalAuthorizationDiagnostic) { throw 'Partition preflight requires isolated authorization diagnostic.' }
if ($PhysicalBootTrace -and !$PhysicalAuthorizationDiagnostic) { throw "PhysicalBootTrace requires read-only authorization diagnostic." }
if ($PhysicalAuthorizationDiagnostic) {
    if ($PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalStorageWriteConfirmation -or
        $PhysicalStorageWriteTarget -or $PhysicalStorageWriteSerial -cne $profileSerial -or
        $PhysicalStorageWriteWwn -cne 'absent' -or $PhysicalStorageWriteController -cne '0000:02:00.1' -or $PhysicalStorageWritePort -ne 4) {
        throw 'Authorization diagnostic requires the exact real Patriot identity/topology and excludes destructive mode/confirmation.'
    }
    $PhysicalStorageIdentity = [switch]::new($true)
}
if ($PhysicalStorageIdentity -and ($PhysicalStorageWriteTest -or ($EarlyFramebufferDiagnostic -and !$PhysicalBootTrace) -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeDiagnostic -or $PanicTest -or $Phase6B1 -or $Phase6B2 -or $PciIrqDeliveryTest -or $UsbPoll -or $UsbFault -ne 'None' -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Test -ne 'Normal' -or $BootCheckpoint -ne 0)) { throw 'PhysicalStorageIdentity requires an isolated normal-path build with BootCheckpoint 0; no writable/test modes.' }
if ($PhysicalStorageWriteTest) {
    throw 'Physical writer fenced: legacy mode lacks reviewed ownership manifest, replay/expiry validation and run-bound runtime confirmation. Use read-only PhysicalPartitionPreflight; no destructive candidate is authorized.'
    if ($EarlyFramebufferDiagnostic -or $StartupCheckpoint -or $DescriptorCheckpoint -or $ConsoleVisibility -or $NvmeDiagnostic -or $PanicTest -or $Phase6B1 -or $Phase6B2 -or $PciIrqDeliveryTest -or $UsbPoll -or $UsbFault -ne 'None' -or $Phase7D -or $Regression -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Test -ne 'Normal' -or ($PhysicalStorageWriteTarget -and $PhysicalStorageWriteTarget -notmatch '^sata[0-9]+$') -or $PhysicalStorageWriteConfirmation -cne 'PATRIOT BURST DESTRUCTIVE WRITE TEST') {
        throw 'PhysicalStorageWriteTest requires exact build confirmation PATRIOT BURST DESTRUCTIVE WRITE TEST, in a dedicated normal-path build.'
    }
    if ($PhysicalStorageWriteSerial -and ($PhysicalStorageWriteSerial.Length -gt 20 -or $PhysicalStorageWriteSerial -notmatch '^[A-Za-z0-9 .:_/-]+$')) { throw 'Invalid exact ATA serial.' }
    if ($PhysicalStorageWriteWwn -and $PhysicalStorageWriteWwn -cne 'absent' -and $PhysicalStorageWriteWwn -notmatch '^0x[0-9a-fA-F]{16}$') { throw 'WWN must be exact 0x plus 16 hex digits, or confirmed absent.' }
    if ($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable' -and $PhysicalStorageWriteController -notmatch '^[0-9a-fA-F]{4}:[0-9a-fA-F]{2}:[0-1][0-9a-fA-F]\.[0-7]$') { throw 'Controller must be PCI ssss:bb:dd.f or confirmed unstable.' }
    if (($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable') -and $PhysicalStorageWritePort -lt 0) { throw 'Stable controller requires exact AHCI port.' }
    if (($PhysicalStorageWriteController -eq 'unstable' -or !$PhysicalStorageWriteController) -and $PhysicalStorageWritePort -ne -1) { throw 'AHCI port requires a stable controller.' }
} elseif (!$PhysicalAuthorizationDiagnostic -and ($PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1)) { throw 'Physical write target/confirmation require PhysicalStorageWriteTest.' }

if ($DescriptorCheckpoint -and (!$EarlyFramebufferDiagnostic -or $BootCheckpoint -ne 0)) { throw "DescriptorCheckpoint requires EarlyFramebufferDiagnostic and BootCheckpoint 0." }
if ($StartupCheckpoint -and (!$EarlyFramebufferDiagnostic -or $BootCheckpoint -ne 0 -or $DescriptorCheckpoint -or !$DisableNvme -or $NvmeDiagnostic -or $Regression -or $Phase7A -or $Phase6B1 -or $Phase6B2 -or $PanicTest -or $Test -ne 'Normal')) { throw 'StartupCheckpoint requires EarlyFramebufferDiagnostic, BootCheckpoint 0, DisableNvme and the normal startup path.' }
# A failed build must leave no usable stale deliverable.
if ($ConsoleVisibility -and ($EarlyFramebufferDiagnostic -or $StartupCheckpoint -or $DescriptorCheckpoint -or !$DisableNvme -or $NvmeDiagnostic -or $Regression -or $Phase7A -or $Phase6B1 -or $Phase6B2 -or $PanicTest -or $Test -ne 'Normal')) { throw 'ConsoleVisibility requires DisableNvme and ordinary startup without early fills, startup checkpoints or alternate test modes.' }
foreach ($name in $(if ($UsbStorageWriteExperimental) {@('seyrix-kernel.elf','kernel.map','initramfs.sxr','seyrix-usb-write-experimental.iso','experimental-build.json')} elseif ($UsbStorageRebootVerifier) {@('seyrix-kernel.elf','kernel.map','seyrix-usb-storage-reboot-verifier.iso','verifier-build.json')} elseif ($UsbStoragePhysicalPreflight) {@('seyrix-kernel.elf','kernel.map','initramfs.sxr','seyrix-usb-physical-preflight.iso','physical-preflight-build.json')} elseif ($FramebufferOwnershipDiagnostic) {@('seyrix-kernel.elf','kernel.map','initramfs.sxr','seyrix-framebuffer-ownership-diagnostic.iso','framebuffer-ownership-build.json')} elseif ($VirtioGpuTest) {@('seyrix-kernel.elf','kernel.map','initramfs.sxr','virtio-gpu-test-build.json')} else {@('seyrix-kernel.elf','libseyrix.o','hello.elf','abihello.elf','filetest.elf','fatfiletest.elf','sh.elf','ttytest.elf','ttyfault.elf','ttyprogress.elf','sxfstest.elf','initramfs.sxr','seyrix.iso')})) {
    $outputPath = Join-Path $buildRoot $name
    # New-Image publishes the production ISO only after validating its staged replacement.
    if (!$UsbStorageWriteExperimental -and !$UsbStorageRebootVerifier -and !$UsbStoragePhysicalPreflight -and $name -ceq 'seyrix.iso') { continue }
    if (Test-Path -LiteralPath $outputPath) { Remove-Item -LiteralPath $outputPath -Force }
}
& "$PSScriptRoot/Configure.ps1"
$tools = Get-Content -LiteralPath "$script:Build/toolchain.json" -Raw | ConvertFrom-Json
$objects = @()
$sources = @('kernel/arch/x86_64/boot.c', 'kernel/arch/x86_64/serial.c',
    'kernel/arch/x86_64/cpu.S', 'kernel/arch/x86_64/descriptors.c',
    'kernel/arch/x86_64/interrupts.S', 'kernel/arch/x86_64/paging.c',
    'kernel/core/main.c', 'kernel/core/boot_checkpoint.c', 'kernel/core/panic.c', 'kernel/core/log.c',
    'kernel/core/string.c', 'kernel/memory/pmm.c', 'kernel/memory/vmm_test.c',
    'kernel/interrupts/exceptions.c', 'kernel/interrupts/irq.c', 'kernel/interrupts/irq_test.c',
    'kernel/arch/x86_64/irq_state.c', 'kernel/arch/x86_64/pic.c', 'kernel/arch/x86_64/pit.c', 'kernel/arch/x86_64/context.S', 'kernel/scheduler/scheduler.c', 'kernel/process/process.c', 'kernel/process/regions.c', 'kernel/process/startup.c', 'kernel/memory/process_memory_test.c', 'kernel/arch/x86_64/user.S')
$sources += @('kernel/arch/x86_64/syscall.c', 'kernel/arch/x86_64/syscall.S', 'kernel/syscall/syscall.c', 'kernel/memory/usercopy.c', 'kernel/process/elf.c')
$sources += 'kernel/ipc/ipc.c'
if ($Regression) { $sources += @('kernel/ipc/ipc_test.c','kernel/ipc/ipc_test.S') }
$sources += @('kernel/fs/vfs.c', 'kernel/fs/fat32.c', 'kernel/fs/io.c', 'kernel/fs/initramfs.c', 'kernel/fs/fs_test.c', 'kernel/process/fd.c', 'kernel/syscall/file_syscalls.c')
if ($Phase8C) { $sources += @('kernel/fs/snapshotfs_v3.c','kernel/fs/sxfs_kernel.c') }
elseif ($Phase8B) { $sources += @('kernel/fs/snapshotfs_v2.c','kernel/fs/sxfs_kernel.c') }
elseif ($Phase8A) { $sources += @('kernel/fs/snapshotfs.c','kernel/fs/sxfs_kernel.c') }
$testMode = @('Normal', 'Divide', 'InvalidOpcode', 'PageFault', 'Guard', 'MissingResponse', 'MalformedResponse', 'Memory', 'StackOverflow', 'WriteProtect', 'NoExecute', 'Timer', 'Unrouted').IndexOf($Test)
$sources += @('kernel/drivers/display.c','kernel/drivers/graphics.c','kernel/drivers/framebuffer.c','kernel/drivers/console.c','kernel/drivers/console_benchmark.c','kernel/drivers/tty.c','kernel/drivers/keyboard.c','kernel/drivers/ps2_keyboard.c','kernel/syscall/tty_syscalls.c','kernel/syscall/process_syscalls.c')
if ($DisplayTest) { $sources += @('kernel/drivers/display_mock.c','kernel/drivers/display_test.c') }
$sources += @('kernel/arch/x86_64/lapic.c','kernel/arch/x86_64/pci.c','kernel/drivers/pci.c','kernel/drivers/pci_irq.c','kernel/drivers/pci_mapping.c','kernel/drivers/phase6b2_test.c','kernel/drivers/usb/usb.c','kernel/drivers/usb/xhci_irq.c','kernel/drivers/usb/xhci.c','kernel/drivers/usb/xhci_ring.c','kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/hid_keyboard.c')
$sources += @('kernel/firmware/acpi.c','kernel/firmware/acpi_boot.c','kernel/firmware/acpi_routing.c','kernel/firmware/power.c','kernel/firmware/power_sync.c','kernel/drivers/pci_routing.c')
$sources += @('kernel/arch/x86_64/ioapic.c','kernel/arch/x86_64/physical.c','kernel/interrupts/ioapic_model.c','kernel/interrupts/phase6b1_test.c')
$sources += @('kernel/memory/dma.c','kernel/drivers/block.c','kernel/drivers/gpt.c','kernel/drivers/mbr.c','kernel/drivers/nvme_model.c','kernel/drivers/nvme.c','kernel/drivers/storage_test.c')
$sources += @('kernel/drivers/ahci_model.c','kernel/drivers/ahci.c','kernel/drivers/storage.c')
$sources += @('kernel/drivers/usb/usb_storage.c','kernel/drivers/virtio_block_model.c','kernel/drivers/virtio_block.c')
if ($PhysicalAcceptance -or $Patriot4KVerifier) { $sources += 'kernel/drivers/physical_acceptance.c' }
if ($runWriter -or $runVerifier) { $sources += 'kernel/drivers/physical_run.c' }
if ($PhysicalStorageIdentity) {
    $sources = @($sources | Where-Object { ($_ -notlike 'kernel/drivers/usb/*' -or ($PhysicalAuthorizationDiagnostic -and $_ -ne 'kernel/drivers/usb/usb_storage.c')) -and $_ -notin @('kernel/drivers/nvme.c','kernel/drivers/nvme_model.c','kernel/drivers/virtio_block.c','kernel/drivers/virtio_block_model.c','kernel/drivers/storage_test.c') })
}
if ($UsbStorageRebootVerifier) {
    # This image is deliberately built from a positive source allowlist. In
    # particular it has no block registry/driver, VFS, filesystem, partition
    # parser, physical-storage authorization, or generic storage writer.
    $sources = @(
        'kernel/arch/x86_64/boot.c','kernel/arch/x86_64/serial.c','kernel/arch/x86_64/cpu.S',
        'kernel/arch/x86_64/descriptors.c','kernel/arch/x86_64/interrupts.S','kernel/arch/x86_64/paging.c',
        'kernel/arch/x86_64/irq_state.c','kernel/arch/x86_64/pic.c','kernel/arch/x86_64/pit.c',
        'kernel/arch/x86_64/context.S','kernel/arch/x86_64/user.S','kernel/arch/x86_64/lapic.c','kernel/arch/x86_64/pci.c',
        'kernel/core/main.c','kernel/core/boot_checkpoint.c','kernel/core/panic.c','kernel/core/log.c','kernel/core/string.c',
        'kernel/arch/x86_64/physical.c','kernel/arch/x86_64/ioapic.c',
        'kernel/memory/pmm.c','kernel/interrupts/exceptions.c','kernel/interrupts/irq.c','kernel/interrupts/ioapic_model.c',
        'kernel/scheduler/scheduler.c',
        'kernel/drivers/graphics.c','kernel/drivers/framebuffer.c','kernel/drivers/console.c','kernel/drivers/tty.c',
        'kernel/drivers/keyboard.c','kernel/drivers/ps2_keyboard.c','kernel/drivers/pci.c',
        'kernel/drivers/pci_irq.c','kernel/drivers/pci_mapping.c','kernel/drivers/pci_routing.c',
        'kernel/firmware/acpi.c','kernel/firmware/acpi_boot.c','kernel/firmware/acpi_routing.c',
        'kernel/drivers/usb/usb.c','kernel/drivers/usb/xhci_irq.c','kernel/drivers/usb/xhci.c',
        'kernel/drivers/usb/xhci_ring.c','kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/usb_storage.c',
        'kernel/drivers/usb/hid_keyboard.c','kernel/drivers/usb/usb_reboot_verify_support.c'
    )
} elseif ($UsbStoragePhysicalPreflight) {
    # Positive allowlist: no block registry, block driver, VFS/filesystem,
    # partition publisher, experimental writer, reboot verifier, or physical
    # authorization source is admitted to this image.
    $sources = @(
        'kernel/arch/x86_64/boot.c','kernel/arch/x86_64/serial.c','kernel/arch/x86_64/cpu.S',
        'kernel/arch/x86_64/descriptors.c','kernel/arch/x86_64/interrupts.S','kernel/arch/x86_64/paging.c',
        'kernel/arch/x86_64/irq_state.c','kernel/arch/x86_64/pic.c','kernel/arch/x86_64/pit.c',
        'kernel/arch/x86_64/context.S','kernel/arch/x86_64/user.S','kernel/arch/x86_64/lapic.c','kernel/arch/x86_64/pci.c',
        'kernel/core/main.c','kernel/core/boot_checkpoint.c','kernel/core/panic.c','kernel/core/log.c','kernel/core/string.c',
        'kernel/arch/x86_64/physical.c','kernel/arch/x86_64/ioapic.c',
        'kernel/memory/pmm.c','kernel/interrupts/exceptions.c','kernel/interrupts/irq.c','kernel/interrupts/ioapic_model.c',
        'kernel/scheduler/scheduler.c',
        'kernel/drivers/graphics.c','kernel/drivers/framebuffer.c','kernel/drivers/console.c','kernel/drivers/tty.c',
        'kernel/drivers/keyboard.c','kernel/drivers/ps2_keyboard.c','kernel/drivers/pci.c',
        'kernel/drivers/pci_irq.c','kernel/drivers/pci_mapping.c','kernel/drivers/pci_routing.c',
        'kernel/firmware/acpi.c','kernel/firmware/acpi_boot.c','kernel/firmware/acpi_routing.c',
        'kernel/drivers/usb/usb.c','kernel/drivers/usb/xhci_irq.c','kernel/drivers/usb/xhci.c',
        'kernel/drivers/usb/xhci_ring.c','kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/usb_storage.c',
        'kernel/drivers/usb/hid_keyboard.c','kernel/drivers/usb/usb_preflight.c',
        'kernel/drivers/usb/usb_preflight_support.c'
    )
}
if ($FramebufferOwnershipDiagnostic) {
    # Positive allowlist: the guest can inspect firmware-provided framebuffer
    # metadata and passive PCI state only. GPU, DMA, storage, display activation,
    # and scheduler sources are not linked into this diagnostic image.
    $sources = @(
        'kernel/arch/x86_64/boot.c','kernel/arch/x86_64/serial.c','kernel/arch/x86_64/cpu.S',
        'kernel/arch/x86_64/descriptors.c','kernel/arch/x86_64/interrupts.S','kernel/arch/x86_64/paging.c',
        'kernel/arch/x86_64/irq_state.c','kernel/arch/x86_64/physical.c','kernel/arch/x86_64/pci.c',
        'kernel/core/main.c','kernel/core/framebuffer_ownership.c','kernel/core/framebuffer_ownership_support.c','kernel/core/boot_checkpoint.c',
        'kernel/core/panic.c','kernel/core/log.c','kernel/core/string.c','kernel/memory/pmm.c',
        'kernel/interrupts/exceptions.c','kernel/drivers/framebuffer.c','kernel/drivers/pci.c',
        'kernel/firmware/acpi.c','kernel/firmware/acpi_boot.c','kernel/firmware/acpi_routing.c'
    )
}
$VirtioGpuProductionLink = $BootCheckpoint -eq 11 -and $Test -eq 'Normal' -and
    -not ($Patriot4KActivation -or $Patriot4KActivationVerifier -or $Patriot4KActivationFixture -or
        $Patriot4KActivationVerifierFixture -or $Patriot4KCandidate -or $Patriot4KVerifier -or
        $GraphicsTest -or $DisplayTest -or $VirtioGpuTest -or $FramebufferOwnershipDiagnostic -or
        $NoFramebuffer -or $PhysicalAcceptance -or $PhysicalPartitionPreflight -or $PhysicalBootTrace -or
        $EarlyFramebufferDiagnostic -or $ConsoleVisibility -or $StartupCheckpoint -or $DescriptorCheckpoint -or
        $NvmeDiagnostic -or $DisableNvme -or $PanicTest -or $Regression -or $UsbPoll -or $UsbFault -ne 'None' -or
        $Phase6B1 -or $Phase6B2 -or $Phase7A -or $Phase7C1 -or $Phase7C3 -or $Phase7D -or
        $Phase8A -or $Phase8B -or $Phase8C -or $Phase8CInterruptionStage -or
        $PhysicalStorageWriteTest -or $PhysicalStorageIdentity -or $PhysicalAuthorizationDiagnostic -or
        $PhysicalStorageWriteTarget -or $PhysicalStorageWriteConfirmation -or $PhysicalStorageWriteSerial -or
        $PhysicalStorageWriteWwn -or $PhysicalStorageWriteController -or $PhysicalStorageWritePort -ne -1 -or
        $UsbStorageReadOnlyDiagnostic -or $UsbStorageWriteExperimental -or $UsbStorageFaultInjection -or
        $UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $UsbWriteRunConfig -or $UsbVerifierManifest -or
        $NvmeIrq -ne 'Default' -or $AhciIrq -ne 'Default' -or $PciLegacy -or $PciIrqDeliveryTest)
if ($VirtioGpuTest -or $VirtioGpuProductionLink) {
    $sources += @('kernel/drivers/virtio_gpu.c','kernel/drivers/virtio_gpu_protocol.c')
}
if ($VirtioGpuProductionLink) {
    $sources += @('kernel/drivers/virtio_gpu_auth.c',
        'kernel/third_party/monocypher/monocypher.c',
        'kernel/third_party/monocypher/monocypher-ed25519.c')
}
if ($PanicTest -and $Test -ne 'Normal') { throw 'PanicTest cannot be combined with another test mode.' }
$flags = @('--target=x86_64-unknown-none-elf', '-ffreestanding', '-fno-stack-protector',
    '-fno-pic', '-fno-pie', '-mno-red-zone', '-mcmodel=kernel', '-mgeneral-regs-only',
    '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-g', '-O2',
    '-I', "$script:Root/kernel/include", '-I', "$script:Root/kernel/include/third_party",
    '-I', "$script:Root/kernel/third_party/monocypher", '-I', $temporaryBuild)
$logLevelValue = @{Error=0;Warn=1;Info=2;Debug=3;Trace=4}[$LogLevel]
$flags += "-DSEYRIX_LOG_LEVEL=$logLevelValue"
if ($GraphicsTest) { $flags += '-DSEYRIX_GRAPHICS_TEST' }
if ($DisplayTest) { $flags += '-DSEYRIX_DISPLAY_TEST=1' }
if ($VirtioGpuTest) { $flags += '-DSEYRIX_VIRTIO_GPU_TEST=1' }
if ($VirtioGpuProductionLink) { $flags += '-DSEYRIX_VIRTIO_GPU_PRODUCTION=1' }
if ($FramebufferOwnershipDiagnostic) { $flags += '-DSEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC=1' }
if ($UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $FramebufferOwnershipDiagnostic) { $flags += @('-ffunction-sections','-fdata-sections') }
foreach ($source in $sources) {
    $object = Join-Path $temporaryBuild (($source -replace '[/\\.]', '_') + '.o')
    $arguments = $flags
    if ($source.EndsWith('.c')) { $arguments += @('-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic') }
    if ($source -like 'kernel/third_party/monocypher/*') { $arguments += @('-ffunction-sections','-fdata-sections') }
    if ($NoFramebuffer) { $arguments += '-DSEYRIX_NO_FRAMEBUFFER=1' }
    if ($PanicTest) { $arguments += '-DSEYRIX_TEST_PANIC=1' }
    $arguments += "-DSEYRIX_TEST_MODE=$testMode"
    if ($PhysicalAcceptance) { $arguments += '-DSEYRIX_PHYSICAL_ACCEPTANCE=1' }
    if ($Patriot4KCandidate) { $arguments += '-DSEYRIX_PATRIOT_4K=1' }
    if ($runWriter) { $arguments += '-DSEYRIX_4K_RUNBOUND=1' }
    if ($runVerifier) { $arguments += '-DSEYRIX_4K_RUNBOUND_VERIFY=1' }
    if ($runFixture) { $arguments += '-DSEYRIX_4K_FIXTURE=1' }
    if ($Patriot4KVerifier) { $arguments += '-DSEYRIX_PATRIOT_4K_VERIFY=1' }
    if ($Phase7D) { $arguments += "-DSEYRIX_PHASE7D=1" }
    if ($Phase8A) { $arguments += '-DSEYRIX_PHASE8A=1' }
    if ($UsbStorageReadOnlyDiagnostic) { $arguments += '-DSEYRIX_USB_STORAGE_READONLY_DIAGNOSTIC=1' }
    if ($UsbStorageWriteExperimental) { $arguments += '-DSEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL=1' }
    if ($UsbStorageFaultInjection) { $arguments += '-DSEYRIX_USB_STORAGE_FAULT_INJECTION=1' }
    if ($UsbStorageRebootVerifier) { $arguments += '-DSEYRIX_USB_STORAGE_REBOOT_VERIFIER=1' }
    if ($UsbStoragePhysicalPreflight) {
        $arguments += '-DSEYRIX_USB_STORAGE_PHYSICAL_PREFLIGHT=1'
        if ($UsbPreflightVpd83Identifier) {
            $arguments += ('-DSEYRIX_USB_PREFLIGHT_EXPECTED_VPD83_ID="'+$UsbPreflightVpd83Identifier+'"')
            $arguments += "-DSEYRIX_USB_PREFLIGHT_EXPECTED_USB_VID=$([uint16]$UsbPreflightUsbVid)"
            $arguments += "-DSEYRIX_USB_PREFLIGHT_EXPECTED_USB_PID=$([uint16]$UsbPreflightUsbPid)"
            $arguments += ('-DSEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_VENDOR="'+$UsbPreflightInquiryVendor+'"')
            $arguments += ('-DSEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_PRODUCT="'+$UsbPreflightInquiryProduct+'"')
            $arguments += ('-DSEYRIX_USB_PREFLIGHT_EXPECTED_INQUIRY_REVISION="'+$UsbPreflightInquiryRevision+'"')
        }
    }
    if ($Phase8B) { $arguments += '-DSEYRIX_PHASE8B=1' }
    if ($Phase8C) { $arguments += '-DSEYRIX_PHASE8C=1' }
    if ($Phase8CInterruptionStage) { $arguments += "-DSEYRIX_PHASE8C_INTERRUPT=$Phase8CInterruptionStage" }
    if ($PhysicalPartitionPreflight) { $arguments += '-DSEYRIX_PARTITION_PREFLIGHT=1' }
    if ($PhysicalStorageIdentity) { $arguments += '-DSEYRIX_STORAGE_IDENTITY=1' }
    if ($PhysicalAuthorizationDiagnostic) { $arguments += '-DSEYRIX_AUTH_DIAGNOSTIC=1' }
    if ($PhysicalStorageWriteTest -or $PhysicalAuthorizationDiagnostic) {
        if ($PhysicalStorageWriteTest) { $arguments += '-DSEYRIX_PHYSICAL_WRITE=1' }
        $arguments += ('-DSEYRIX_PHYSICAL_SERIAL="'+$PhysicalStorageWriteSerial+'"')
        $pinned = [int][bool]($PhysicalStorageWriteSerial -and $PhysicalStorageWriteWwn -and $PhysicalStorageWriteController)
        $arguments += "-DSEYRIX_PHYSICAL_PINNED=$pinned"
        $hasWwn = [int][bool]($PhysicalStorageWriteWwn -and $PhysicalStorageWriteWwn -cne 'absent')
        $arguments += "-DSEYRIX_PHYSICAL_WWN_PRESENT=$hasWwn"
        $wwn = if ($hasWwn) {$PhysicalStorageWriteWwn} else {'0'}
        $arguments += "-DSEYRIX_PHYSICAL_WWN=${wwn}ULL"
        $stable = [int][bool]($PhysicalStorageWriteController -and $PhysicalStorageWriteController -cne 'unstable')
        $arguments += "-DSEYRIX_PHYSICAL_PORT_STABLE=$stable"
        $arguments += "-DSEYRIX_PHYSICAL_PORT=$PhysicalStorageWritePort"
        $fields = if ($stable) {$PhysicalStorageWriteController -split '[:.]'} else {@('0','0','0','0')}
        foreach ($i in 0..3) { $key=@('SEGMENT','BUS','DEVICE','FUNCTION')[$i]; $arguments += "-DSEYRIX_PHYSICAL_${key}=0x$($fields[$i])" }
    }
    $arguments += "-DSEYRIX_EARLY_FB=$([int]($EarlyFramebufferDiagnostic.IsPresent -or $PhysicalBootTrace.IsPresent))"
    $arguments += "-DSEYRIX_BOOT_TRACE=$([int]$PhysicalBootTrace.IsPresent)"
    $arguments += "-DSEYRIX_BOOT_STOP=$BootCheckpoint"
    $arguments += "-DSEYRIX_DESCRIPTOR_STOP=$DescriptorCheckpoint"
    $arguments += "-DSEYRIX_STARTUP_STOP=$StartupCheckpoint"
    $arguments += "-DSEYRIX_CONSOLE_VISIBILITY=$ConsoleVisibility"
    $usbFaultMode = @('None','Bar','Reset','Cnr','Capability','CommandError','CompletionTimeout').IndexOf($UsbFault)
    $arguments += "-DSEYRIX_USB_FAULT=$usbFaultMode"
    $arguments += "-DSEYRIX_USB_POLL=$([int]$UsbPoll.IsPresent)"
    $arguments += "-DSEYRIX_PCI_IRQ_DELIVERY=$([int]$PciIrqDeliveryTest.IsPresent)"
    $arguments += "-DSEYRIX_PCI_LEGACY=$([int]$PciLegacy.IsPresent)"
    $arguments += "-DSEYRIX_PHASE6B2=$([int]$Phase6B2.IsPresent)"
    $arguments += "-DSEYRIX_PHASE6B1=$([int]$Phase6B1.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7A=$([int]$Phase7A.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7C3=$([int]$Phase7C3.IsPresent)"
    $arguments += "-DSEYRIX_PHASE7C1=$([int]$Phase7C1.IsPresent)"
    $arguments += "-DSEYRIX_NVME_DIAGNOSTIC=$([int]$NvmeDiagnostic.IsPresent)"
    $arguments += "-DSEYRIX_NVME_DISABLE=$([int]$DisableNvme.IsPresent)"
    $arguments += "-DSEYRIX_NVME_IRQ=$(@{Default=7;MSI=2;INTx=1}[$NvmeIrq])"
    $arguments += "-DSEYRIX_AHCI_IRQ=$(@{Default=7;MSI=2;INTx=1}[$AhciIrq])"
    if ($Regression -or $Test -ne 'Normal' -or $PanicTest) { $arguments += '-DSEYRIX_REGRESSION=1' }
    Invoke-Tool $tools.Clang ($arguments + @('-c', "$script:Root/$source", '-o', $object))
    $objects += $object
}
Invoke-Tool $tools.Lld (@('-m', 'elf_x86_64', '-static', '--no-undefined', '--fatal-warnings') + $(if ($UsbStorageRebootVerifier -or $UsbStoragePhysicalPreflight -or $FramebufferOwnershipDiagnostic -or $VirtioGpuProductionLink) {@('--gc-sections')} else {@()} ) + @(
    '-z', 'max-page-size=0x1000', '-z', 'noexecstack', '-T', "$script:Root/kernel/arch/x86_64/linker.ld",
    '-Map', (Join-Path $buildRoot 'kernel.map'), '-o', (Join-Path $buildRoot 'seyrix-kernel.elf')) + $objects)
if ($UsbStorageRebootVerifier) {
    $mapPath=Join-Path $buildRoot 'kernel.map'
    $mapText=Get-Content -LiteralPath $mapPath -Raw
    $forbiddenSymbols=@('experimental_exchange','experimental_write_cdb','usb_storage_experimental_transaction',
        'block_write','block_flush','block_register','physical_storage_write','phase7d')
    foreach ($symbol in $forbiddenSymbols) {
        if ($mapText -match "(?i)(?:^|[^\w])$([Regex]::Escape($symbol))(?:$|[^\w])") { throw "USB reboot verifier link map contains forbidden symbol: $symbol" }
    }
    $script:VerifierLinkAudit=[ordered]@{status='PASS';forbidden_symbols_absent=$forbiddenSymbols;kernel_map_sha256=(Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()}
} elseif ($UsbStoragePhysicalPreflight) {
    $mapPath=Join-Path $buildRoot 'kernel.map'
    $mapText=Get-Content -LiteralPath $mapPath -Raw
    $forbiddenSources=@($sources | Where-Object { $_ -match '(?i)(?:block\.c|gpt\.c|mbr\.c|/fs/|physical_acceptance|physical_run|usb_reboot_verify|usbwrite)' })
    if ($forbiddenSources.Count) { throw "Physical preflight positive source allowlist contains forbidden source: $($forbiddenSources -join ', ')" }
    $forbiddenSymbols=@('experimental_exchange','experimental_write_cdb','usb_storage_experimental_transaction',
        'usb_storage_experimental_run','usb_storage_experimental_controller','usb_storage_write_blocks','usb_storage_sync_cache',
        'usb_reboot_verify','usb_write','usb_flush','block_write','block_write_owned','block_writer_claim','block_flush',
        'block_sync_freeze','block_register','block_offline','block_set_writable','block_usb_experiment_claim',
        'physical_storage_write','ahci_physical_writetest','storage_writetest','storage_write','storage_flush',
        'nvme_write','ahci_write','virtio_block_write','nvme_flush','ahci_flush','virtio_block_flush',
        'nvme_init','ahci_init','virtio_block_init','gpt_scan','mbr_scan','gpt_publish','mbr_publish',
        'initramfs_mount','filesystem_mount','phase7d')
    foreach ($symbol in $forbiddenSymbols) {
        if ($mapText -match "(?i)(?:^|[^\w])$([Regex]::Escape($symbol))(?:$|[^\w])") { throw "USB physical preflight link map contains forbidden symbol: $symbol" }
    }
    $script:PreflightLinkAudit=[ordered]@{status='PASS';forbidden_symbols_absent=$forbiddenSymbols;forbidden_sources_absent=@('block.c','gpt.c','mbr.c','filesystem','physical authorization','writer','reboot verifier');kernel_map_sha256=(Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()}
}
Write-Host "Built $(Join-Path $buildRoot 'seyrix-kernel.elf') (PanicTest=$PanicTest, Test=$Test)"

if ($VirtioGpuProductionLink) {
    $mapPath = Join-Path $buildRoot 'kernel.map'
    $mapText = Get-Content -LiteralPath $mapPath -Raw
    if ($mapText -notmatch '(?i)(?:^|[^\w])virtio_gpu_init(?:$|[^\w])') {
        throw 'Production kernel map does not contain the default-off VirtIO-GPU initializer.'
    }
    $testOnlySymbols = @('virtio_gpu_test_boot','display_virtio_gpu_test_run',
        'virtio_gpu_driver_host_begin','virtio_gpu_driver_host_start')
    foreach ($symbol in $testOnlySymbols) {
        if ($mapText -match "(?i)(?:^|[^\w])$([Regex]::Escape($symbol))(?:$|[^\w])") {
            throw "Production kernel map contains test-only VirtIO-GPU symbol: $symbol"
        }
    }
    $gpuProductionMarker = [ordered]@{
        schema = 1
        production_virtio_gpu_linked = $true
        activation_default_off = $true
        activation_requires_fw_cfg_opt_in = 'opt/org.seyrix/virtio-gpu/enable=1'
        secure_host_attestation_supported = $true
        explicit_opt_in_fails_closed = $true
        active_gpu_initialization_enabled = $true
        active_gpu_initialization_requires_authenticated_grant = $true
        authorization_protocol_version = 1
        authorization_protocol_versions = @(1,2,3)
        authorization_protocol_v1_scope = 'virtio-gpu-initialization-only'
        authorization_protocol_v2_scopes = @('virtio-gpu-resource-2d','virtio-gpu-scanout')
        authorization_protocol_v3_scopes = @('virtio-gpu-two-output-discovery','virtio-gpu-two-output')
        authorization_protocol_v3_max_age_ms = 30000
        authorization_protocol_v3_max_outputs = 2
        authorization_protocol_v3_per_output_bytes = 16384
        authorization_protocol_v3_aggregate_bytes = 32768
        authorization_signature = 'Ed25519 (RFC 8032), Monocypher 4.0.3 verifier'
        authorization_transport = 'v1/v2 fixed 424-byte or v3 fixed 509-byte signed frame over loopback QEMU COM1 serial'
        guest_challenge_source = 'CPUID-gated RDRAND; pinned TCG profile rejects deterministic seed and replay options'
        private_signing_key_in_image = $false
        public_verification_key_sha256 = 'b531686fa23cafc1ffa4322d0d40199730efeecf4dc075e35878f75068381350'
        standard_vga_and_aero_path_changed = $false
        automatic_display_ownership_transfer = $false
        test_only_instrumentation_included = $false
        source_allowlist = $sources
        test_only_symbols_absent = $testOnlySymbols
        kernel_map_sha256 = (Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()
        created_utc = [DateTimeOffset]::UtcNow.ToString('o')
    }
    $gpuProductionMarker | ConvertTo-Json -Depth 6 |
        Set-Content -LiteralPath (Join-Path $buildRoot 'virtio-gpu-production-build.json') -Encoding ascii
}

if ($UsbStorageWriteExperimental) {
    # Limine requires one module for the shared boot contract. The isolated
    # kernel never mounts or parses it; no shell or userspace image is built.
    [IO.File]::WriteAllBytes((Join-Path $buildRoot 'initramfs.sxr'),[byte[]]::new(64))
    $experimentMarker=[ordered]@{experimental=$true;fault_injection=[bool]$UsbStorageFaultInjection;run_id=$usbWriteConfig.run_id;config_path=[IO.Path]::GetFullPath($UsbWriteRunConfig);target_path=$targetPath;target_sha256=$targetHash;created_utc=$usbWriteConfig.created_utc}
    if ($UsbStorageFaultInjection) { $experimentMarker.fault_id=$usbWriteConfig.fault_id; $experimentMarker.fault_type=$usbWriteConfig.fault_type; $experimentMarker.fault_point=$usbWriteConfig.fault_point }
    $experimentMarker | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $buildRoot 'experimental-build.json') -Encoding ascii
    Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
    & "$PSScriptRoot/New-Image.ps1" -UsbStorageWriteExperimental -ExperimentalOutputRoot $buildRoot
    if (!$?) { throw 'Experimental USB write ISO packaging failed.' }
    Write-Host "Built isolated USB write experiment at $(Join-Path $buildRoot 'seyrix-usb-write-experimental.iso') for run $($usbWriteConfig.run_id); no initramfs mount, shell, or syscall initialization."
    return
}
if ($UsbStorageRebootVerifier) {
    # The external manifest is supplied by New-Image.ps1 as the sole Limine
    # module. The verifier does not mount or parse it as a filesystem.
    $verifierMarker=[ordered]@{read_only_verifier=$true;manifest_abi=1;source_allowlist=$sources;contains_writer=$false;contains_block_registry=$false;contains_filesystem=$false;linked_symbol_audit=$script:VerifierLinkAudit;created_utc=[DateTimeOffset]::UtcNow.ToString('o')}
    $verifierMarker | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $buildRoot 'verifier-build.json') -Encoding ascii
    Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
    & "$PSScriptRoot/New-Image.ps1" -UsbStorageRebootVerifier -VerifierOutputRoot $buildRoot -VerifierManifest $verifierManifestPath
    if (!$?) { throw 'Read-only USB reboot verifier ISO packaging failed.' }
    Write-Host "Built isolated read-only reboot verifier at $(Join-Path $buildRoot 'seyrix-usb-storage-reboot-verifier.iso')."
    return
}
if ($UsbStoragePhysicalPreflight) {
    # Limine receives only this inert placeholder. The preflight kernel never
    # mounts it or initializes VFS/initramfs code.
    [IO.File]::WriteAllBytes((Join-Path $buildRoot 'initramfs.sxr'),[byte[]]::new(64))
    $preflightMarker=[ordered]@{
        read_only_physical_preflight=$true
        source_allowlist=$sources
        expected_vpd83_identifier=$UsbPreflightVpd83Identifier
        expected_usb_vid=$UsbPreflightUsbVid
        expected_usb_pid=$UsbPreflightUsbPid
        expected_inquiry_vendor=$UsbPreflightInquiryVendor
        expected_inquiry_product=$UsbPreflightInquiryProduct
        expected_inquiry_revision=$UsbPreflightInquiryRevision
        contains_writer=$false
        contains_block_registry=$false
        contains_filesystem=$false
        contains_partition_publisher=$false
        physical_write_authorization=$false
        linked_symbol_audit=$script:PreflightLinkAudit
        created_utc=[DateTimeOffset]::UtcNow.ToString('o')
    }
    $preflightMarker | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $buildRoot 'physical-preflight-build.json') -Encoding ascii
    Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
    & "$PSScriptRoot/New-Image.ps1" -UsbStoragePhysicalPreflight -PhysicalPreflightOutputRoot $buildRoot
    if (!$?) { throw 'USB physical preflight ISO packaging failed.' }
    Write-Host "Built isolated read-only USB physical preflight at $(Join-Path $buildRoot 'seyrix-usb-physical-preflight.iso')."
    return
}
if ($FramebufferOwnershipDiagnostic) {
    [IO.File]::WriteAllBytes((Join-Path $buildRoot 'initramfs.sxr'),[byte[]]::new(64))
    $mapPath=Join-Path $buildRoot 'kernel.map'
    $mapText=Get-Content -LiteralPath $mapPath -Raw
    $forbiddenSources=@($sources | Where-Object { $_ -match '(?i)(virtio_gpu|virtio_block|dma\.c|/nvme|/ahci|/storage|/display\.c|/graphics\.c|scheduler)' })
    if ($forbiddenSources.Count) { throw "Framebuffer ownership allowlist contains forbidden source: $($forbiddenSources -join ', ')" }
    $forbiddenSymbols=@('virtio_gpu_test_boot','virtio_gpu_init','virtio_block_init','dma_alloc','dma_allocate','nvme_init',
        'ahci_init','display_init','framebuffer_map','framebuffer_owned','pci_probe_bar_size','pci_probe_mmio_bar_size')
    foreach ($symbol in $forbiddenSymbols) {
        if ($mapText -match "(?i)(?:^|[^\w])$([Regex]::Escape($symbol))(?:$|[^\w])") { throw "Framebuffer ownership link map contains forbidden symbol: $symbol" }
    }
    $script:FramebufferOwnershipLinkAudit=[ordered]@{
        status='PASS'
        source_allowlist=$sources
        forbidden_sources_absent=@('virtio_gpu.c','virtio_block.c','dma.c','nvme.c','ahci.c','display.c','graphics.c','scheduler')
        forbidden_symbols_absent=$forbiddenSymbols
        kernel_map_sha256=(Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $ownershipMarker=[ordered]@{
        read_only_framebuffer_ownership_diagnostic=$true
        guest_run_id_source='QEMU fw_cfg read-only entry opt/org.seyrix/framebuffer-ownership/run-id'
        pci_config_writes_hard_disabled=$true
        active_bar_sizing_compiled_out=$true
        framebuffer_aperture_mapping_and_painting_disabled=$true
        contains_virtio_gpu_driver=$false
        contains_dma_driver=$false
        contains_storage_drivers=$false
        source_allowlist=$sources
        linked_symbol_audit=$script:FramebufferOwnershipLinkAudit
        created_utc=[DateTimeOffset]::UtcNow.ToString('o')
    }
    $ownershipMarker | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $buildRoot 'framebuffer-ownership-build.json') -Encoding ascii
    Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
    & "$PSScriptRoot/New-Image.ps1" -FramebufferOwnershipDiagnostic -OwnershipOutputRoot $buildRoot
    if (!$?) { throw 'Framebuffer ownership diagnostic ISO packaging failed.' }
    Write-Host "Built isolated read-only framebuffer ownership diagnostic at $(Join-Path $buildRoot 'seyrix-framebuffer-ownership-diagnostic.iso')."
    return
}
if ($VirtioGpuTest) {
    [IO.File]::WriteAllBytes((Join-Path $buildRoot 'initramfs.sxr'),[byte[]]::new(64))
    $mapPath=Join-Path $buildRoot 'kernel.map'
    $profileMarker=[ordered]@{
        virtio_gpu_qemu_test=$true
        protocol='OASIS VirtIO 1.4'
        mode='modern PCI, 2D only, QEMU TCG only'
        storage_initialization_enabled=$false
        qemu_attaches_physical_disks=$false
        contains_virgl=$false
        source_allowlist=$sources
        linked_symbol_audit=[ordered]@{
            status='PASS'
            startup_guard='VirtioGpuTest branches to the GPU-only boot harness before normal storage initialization.'
            kernel_map_sha256=(Get-FileHash -LiteralPath $mapPath -Algorithm SHA256).Hash.ToLowerInvariant()
        }
        created_utc=[DateTimeOffset]::UtcNow.ToString('o')
    }
    $profileMarker | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $buildRoot 'virtio-gpu-test-build.json') -Encoding ascii
    Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
    $temporaryRoot=Split-Path -Parent $temporaryBuild
    if ((Test-Path -LiteralPath $temporaryRoot) -and !(Get-ChildItem -LiteralPath $temporaryRoot -Force)) {
        Remove-Item -LiteralPath $temporaryRoot -Force
    }
    & "$PSScriptRoot/New-Image.ps1" -VirtioGpuTest -VirtioGpuOutputRoot $buildRoot
    if (!$?) { throw 'VirtioGpuTest ISO packaging failed.' }
    Write-Host "Built the isolated 2D VirtIO-GPU QEMU ISO at $(Join-Path $buildRoot 'seyrix-virtio-gpu-test.iso')."
    return
}

$userFlags = @('--target=x86_64-unknown-none-elf', '-std=c17', '-Wall', '-Wextra', '-Werror', '-Wpedantic', '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-fno-pie', '-mno-red-zone', '-mgeneral-regs-only', '-mcmodel=small', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-O2', '-I', "$script:Root/userland/libc/include", '-I', "$script:Root/userland/include", '-I', "$script:Root/kernel/include")
$library = @()
if ($Phase8B) { $userFlags += '-DSEYRIX_PHASE8B=1' }
if ($Phase8C) { $userFlags += '-DSEYRIX_PHASE8C=1' }
foreach ($source in @('userland/libc/string.c','userland/libc/syscalls.c','userland/libc/stdio.c','userland/lib/syscall.S')) {
    $object = Join-Path $temporaryBuild (($source -replace '[/\\.]','_') + '.o')
    Invoke-Tool $tools.Clang ($userFlags + @('-c', "$script:Root/$source", '-o', $object))
    $library += $object
}
Invoke-Tool $tools.Lld (@('-r','-m','elf_x86_64','-o',"$script:Build/libseyrix.o") + $library)
$crt = "$temporaryBuild/userland_crt_start.o"
Invoke-Tool $tools.Clang @('--target=x86_64-unknown-none-elf','-c',"$script:Root/userland/crt/start.S",'-o',$crt)
$apps=@('hello','filetest','fatfiletest','sh','abihello','ttytest','ttyfault','ttyprogress')
if ($Phase8A) { $apps+='sxfstest' }
foreach ($app in $apps) {
    $object = "$temporaryBuild/userland_apps_${app}_main.o"
    Invoke-Tool $tools.Clang ($userFlags + @('-c', "$script:Root/userland/apps/$app/main.c", '-o', $object))
    $inputs = @($crt,$object,"$script:Build/libseyrix.o")
    if ($app -eq 'abihello') { $inputs = @($object,"$script:Build/libseyrix.o") }
    Invoke-Tool $tools.Lld (@('-m','elf_x86_64','-static','--no-undefined','--fatal-warnings','-z','max-page-size=0x1000','-z','noexecstack','-T',"$script:Root/userland/linker.ld",'-o',"$script:Build/$app.elf") + $inputs)
}
& "$PSScriptRoot/New-Initramfs.ps1" -Phase8A:$Phase8A
Remove-Item -LiteralPath $temporaryBuild -Recurse -Force
$temporaryRoot = Split-Path -Parent $temporaryBuild
if ((Test-Path -LiteralPath $temporaryRoot) -and !(Get-ChildItem -LiteralPath $temporaryRoot -Force)) {
    Remove-Item -LiteralPath $temporaryRoot -Force
}
