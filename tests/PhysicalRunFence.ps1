param([string]$ArtifactDirectory='')
. "$PSScriptRoot/../scripts/Common.ps1"
foreach ($mode in @('Patriot4KActivation','Patriot4KActivationVerifier','Patriot4KActivationFixture','Patriot4KActivationVerifierFixture')) {
    foreach ($extra in @(@{Patriot4KCandidate=$true},@{Patriot4KVerifier=$true},@{PhysicalAcceptance=$true},@{PhysicalStorageWriteTest=$true},@{PhysicalStorageWriteSerial='OTHER'},@{PhysicalStorageWriteController='0000:00:00.0'},@{PhysicalStorageWritePort=3},@{Phase7D=$true},@{BootCheckpoint=11})) {
        $args=@{BootCheckpoint=0};$args[$mode]=$true;foreach ($key in $extra.Keys) { $args[$key]=$extra[$key] }
        $refused=$false;try { & "$PSScriptRoot/../scripts/Build.ps1" @args } catch { $refused=$true }
        if (!$refused) { throw "Run-bound override fence failed: $mode / $($extra.Keys)" }
    }
}
if ($ArtifactDirectory) {
    foreach ($mode in @('fixture-writer','fixture-verifier','release-writer','release-verifier')) {
        $path=Join-Path $ArtifactDirectory "$mode/kernel.map"
        if (!(Test-Path -LiteralPath $path)) { throw "Missing map: $mode" }
        $map=Get-Content -LiteralPath $path -Raw
        $forbidden=@('ahci_physical_writetest','tty_acceptance_confirmation','tty_physical_confirmation','nvme_init','virtio_block_init','usb_bot_command')
        if ($mode -like '*verifier') { $forbidden+=@('block_write','block_flush','block_physical_authorize','acceptance_execute','run_begin','run_take_write','run_take_flush','run_submit_gate','write_blocks','flush_blocks') }
        foreach ($symbol in $forbidden) { if ($map -match ('\b'+$symbol+'\b')) { throw "Forbidden $mode symbol: $symbol" } }
        $required=@('run_hash','gpt_scratch_fingerprint','tty_runbound_line')
        if ($mode -like '*writer') { $required+=@('run_begin','run_take_write','run_take_flush','run_submit_gate','run_commit') }
        else { $required+='run_record_verify' }
        foreach ($symbol in $required) { if ($map -notmatch ('\b'+$symbol+'\b')) { throw "Required $mode symbol absent: $symbol" } }
    }
}
Write-Host 'PASS: isolated run-bound modes, exact pinned profile, legacy/override refusal and supplied writer/read-only symbol maps.'
