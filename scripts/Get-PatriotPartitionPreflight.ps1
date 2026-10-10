param([Parameter(Mandatory=$true)][string]$OutputPath)
$ErrorActionPreference='Stop'
$candidates=@(Get-Disk | Where-Object {$_.FriendlyName -ceq 'Patriot Burst' -and $_.SerialNumber.Trim() -ceq '7FEF070A0C0800285881'})
if ($candidates.Count -ne 1) {throw 'Exact unique Patriot unavailable; no raw reads attempted.'}
$target=$candidates[0]
if ($target.BusType -ne 'SATA' -or $target.Size -ne 240057409536 -or $target.LogicalSectorSize -ne 512) {throw 'Geometry/backend mismatch; no raw reads attempted.'}
$partitions=@(Get-Partition -DiskNumber $target.Number | ForEach-Object {
    [ordered]@{number=$_.PartitionNumber;firstLba=$_.Offset/512;lastLba=($_.Offset+$_.Size)/512-1;gptType=$_.GptType;
        scratchOverlap=($_.Offset/512 -le 468861031 -and ($_.Offset+$_.Size)/512-1 -ge 468861000)}
})
$raw=$null; $rawResult='NOT READ'; $primarySignature=$null
try {
    # Read-only handle. No write handle, lock, dismount, format or disk state changes.
    $raw=[IO.File]::Open(('\\.\PhysicalDrive'+$target.Number),[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
    $bytes=New-Object byte[] 512
    $null=$raw.Seek(512,[IO.SeekOrigin]::Begin)
    if ($raw.Read($bytes,0,512) -ne 512) {throw 'Incomplete primary GPT sector read'}
    $primarySignature=[Text.Encoding]::ASCII.GetString($bytes,0,8)
    $rawResult='Primary sector read only; full metadata validation still required in Seyrix'
} catch {$rawResult=$_.Exception.Message} finally {if ($raw) {$raw.Dispose()}}
[ordered]@{captured=(Get-Date).ToString('o');model=$target.FriendlyName;serial=$target.SerialNumber.Trim();
    diskNumberDisplayOnly=$target.Number;bus=[string]$target.BusType;bytes=$target.Size;sectors=$target.Size/512;sectorBytes=512;
    partitionStyle=[string]$target.PartitionStyle;partitions=$partitions;scratchFirst=468861000;scratchLast=468861031;scratchBytes=16384;
    rawReadResult=$rawResult;primarySignature=$primarySignature;audit='PENDING';
    reason='Windows partition enumeration is supporting evidence only; both raw GPT copies and metadata ownership are unverified.';
    destructiveOperations=0} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $OutputPath -Encoding utf8
