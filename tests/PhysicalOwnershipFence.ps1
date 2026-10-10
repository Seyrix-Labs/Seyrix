. "$PSScriptRoot/../scripts/Common.ps1"
# Refusal coverage only. This is not a runtime authorization implementation.
foreach ($options in @(
    @{},
    @{PhysicalStorageWriteConfirmation='PATRIOT BURST DESTRUCTIVE WRITE TEST';PhysicalStorageWriteSerial='7FEF070A0C0800285881';PhysicalStorageWriteWwn='absent';PhysicalStorageWriteController='0000:02:00.1';PhysicalStorageWritePort=4},
    @{PhysicalStorageWriteSerial='WRONG';PhysicalStorageWriteController='0000:00:1f.2';PhysicalStorageWritePort=0}
)) {
    $rejected=$false
    try { & "$PSScriptRoot/../scripts/Build.ps1" -BootCheckpoint 0 -PhysicalStorageWriteTest @options }
    catch { if ($_.Exception.Message -notlike 'Physical writer fenced:*') {throw}; $rejected=$true }
    if (!$rejected) {throw 'Legacy physical writer unexpectedly enabled'}
}
Write-Host 'PASS: missing authorization, legacy confirmation with exact identity, and mismatched identity all refuse physical build before compilation/I/O.'
