. "$PSScriptRoot/../scripts/Common.ps1"
$kernel=Join-Path $script:Build 'seyrix-kernel.elf'
$before=if (Test-Path -LiteralPath $kernel) {(Get-FileHash -LiteralPath $kernel).Hash} else {$null}
foreach ($extra in @(@{PhysicalStorageWriteTest=$true},@{PhysicalStorageWriteSerial='OTHER'},@{PhysicalStorageWriteController='unstable'},@{PhysicalStorageWritePort=3},@{PhysicalStorageWriteWwn='0x500123456789abcd'},@{PhysicalStorageIdentity=$true},@{PhysicalPartitionPreflight=$true},@{Phase7D=$true},@{ConsoleVisibility=1},@{UsbFault='CompletionTimeout'},@{BootCheckpoint=11})) {
    $arguments=@{PhysicalAcceptance=$true;BootCheckpoint=0}
    foreach ($key in $extra.Keys) {$arguments[$key]=$extra[$key]}
    $rejected=$false
    try { & "$PSScriptRoot/../scripts/Build.ps1" @arguments } catch { $rejected=$true }
    if (!$rejected) {throw 'Acceptance isolation fence failed.'}
    if ($before -and (Get-FileHash -LiteralPath $kernel).Hash -ne $before) {throw 'Rejected build modified the ordinary artifact.'}
}
Write-Host 'PASS: acceptance identity overrides, legacy mode, mixed test modes, faults and checkpoints rejected before compilation; ordinary artifact unchanged.'
