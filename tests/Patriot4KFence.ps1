param([string]$ArtifactDirectory='')
. "$PSScriptRoot/../scripts/Common.ps1"
foreach ($mode in @('Patriot4KCandidate','Patriot4KVerifier')) {
    foreach ($extra in @(@{Patriot4KCandidate=$true;Patriot4KVerifier=$true},@{PhysicalAcceptance=$true},@{PhysicalStorageWriteTest=$true},@{PhysicalStorageWriteSerial='OTHER'},@{PhysicalStorageWriteConfirmation='APPROVE'},@{PhysicalStorageWritePort=3},@{Phase7D=$true},@{GraphicsTest=$true},@{BootCheckpoint=11})) {
        $argv=@{BootCheckpoint=0};$argv[$mode]=$true
        foreach ($key in $extra.Keys) { $argv[$key]=$extra[$key] }
        $refused=$false
        try { & "$PSScriptRoot/../scripts/Build.ps1" @argv } catch { $refused=$true }
        if (!$refused) { throw "4K fence failed: $mode / $($extra.Keys)" }
    }
}
if ($ArtifactDirectory) {
    foreach ($mode in @('candidate','verifier')) {
        $map=Get-Content -Raw -LiteralPath "$ArtifactDirectory/$mode/kernel.map"
        $forbidden=@('ahci_physical_writetest','tty_physical_confirmation','tty_acceptance_confirmation','nvme_init','virtio_block_init','usb_bot_command')
        if ($mode -eq 'verifier') { $forbidden+=@('block_write','block_flush','block_physical_authorize','acceptance_execute','write_blocks','flush_blocks') }
        foreach ($symbol in $forbidden) { if ($map -match ('\b'+$symbol+'\b')) { throw "Forbidden $mode symbol: $symbol" } }
        foreach ($symbol in @('acceptance_verify','gpt_scratch_inspect','framebuffer_console_navigate')) { if ($map -notmatch ('\b'+$symbol+'\b')) { throw "Required $mode symbol missing: $symbol" } }
    }
}
Write-Host 'PASS: 4KiB override/mode fences and supplied candidate/verifier symbol maps.'
