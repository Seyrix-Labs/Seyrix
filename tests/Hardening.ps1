# Host checks and optional disposable QEMU CD boots. No raw disks/passthrough.
param([switch]$Qemu)
. "$PSScriptRoot/../scripts/Common.ps1"
$runner=(Get-Process -Id $PID).Path
$python=if($env:SEYRIX_PYTHON){$env:SEYRIX_PYTHON}else{throw 'Set SEYRIX_PYTHON to the host interpreter.'}
$directory="$script:Build/verification/kernel-hardening-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
New-Item -ItemType Directory $directory | Out-Null
$results=@()
function Step([string]$name,[string]$exe,[string[]]$options,[switch]$Required) {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    & $exe @options *> "$directory/$name.log"
    $code=$LASTEXITCODE
    $script:results+=@{name=$name;exitCode=$code;elapsedSeconds=[Math]::Round($timer.Elapsed.TotalSeconds,2)}
    $script:results | ConvertTo-Json -Depth 5 | Set-Content "$directory/results.json"
    Write-Host "$name exit=$code"
    if($Required -and $code -ne 0) {throw "Preparation failed: $name; see $directory/$name.log"}
}
Step 'nativehello' $runner @('-NoProfile','-File',"$script:Root/scripts/Build-App.ps1",'-Source',"$script:Root/userland/apps/nativehello/main.c")
$hosts=@('Acpi','Pci','Routing','SharedIntx','DmaHost','StorageHost','AhciHost','NvmeHost','NvmeDiagnosticHost','VirtioHost','SerialBootHost','ConsoleHost','FramebufferLayout','UsbTopology','Fat32Host','SnapshotFsHost','SxfsVfsHost','SxfsV2Host','SxfsV3Host','SxfsV3VfsHost','PowerSyncHost','PhysicalBlockHost','PhysicalAcceptanceHost','AhciAcceptanceHost','PartitionPreflightHost','Phase8EHost','Phase8FHost','Phase8FOptimizationHost','Phase8GHost','HardeningHost','PhysicalOwnershipFence','PhysicalAcceptanceFence','Phase7E')
foreach($name in $hosts) {
    $options=@('-NoProfile','-File',"$PSScriptRoot/$name.ps1")
    if($name -eq 'Phase7E') {$options+=@('-SkipBuild','-SkipQemu')}
    if($name -in @('Phase8EHost','Phase8FHost','Phase8GHost')) {$options+=@('-EvidenceName',($name.Substring(0,7).ToLower()+'-hardening'))}
    Step $name $runner $options
}
if(@($results | Where-Object {$_.exitCode -ne 0}).Count) {throw "Host checks failed; see $directory/results.json"}
if($Qemu) {
    Step 'regression-build' $runner @('-NoProfile','-File',"$script:Root/scripts/Build.ps1",'-Regression','-BootCheckpoint','0') -Required
    Step 'regression-image' $runner @('-NoProfile','-File',"$script:Root/scripts/New-Image.ps1") -Required
    foreach($ram in @(64,128,256)) {
        Step "regression-$ram" $python @("$PSScriptRoot/hardening_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--regression','--ram',[string]$ram,'--output',"$directory/regression-$ram")
    }
    Step 'ordinary-build' $runner @('-NoProfile','-File',"$script:Root/scripts/Build.ps1",'-BootCheckpoint','0') -Required
    Step 'native-hardening' $runner @('-NoProfile','-File',"$script:Root/scripts/Build-App.ps1",'-Source',"$script:Root/userland/apps/hardening/main.c",'-Output',"$script:Build/hardening.elf") -Required
    Step 'ordinary-image' $runner @('-NoProfile','-File',"$script:Root/scripts/New-Image.ps1",'-Hardening') -Required
    foreach($ram in @(64,128,256)) {
        Step "ordinary-$ram" $python @("$PSScriptRoot/hardening_qemu.py",'--qemu',(Get-Qemu),'--iso',"$script:Build/seyrix.iso",'--ram',[string]$ram,'--output',"$directory/ordinary-$ram")
    }
}
if(@($results | Where-Object {$_.exitCode -ne 0}).Count) {throw "Checks failed; see $directory/results.json"}
Write-Host "PASS: kernel hardening checks. Evidence: $directory"
