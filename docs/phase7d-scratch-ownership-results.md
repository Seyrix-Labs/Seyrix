# Phase 7D scratch ownership results

See `phase7d-scratch-ownership-investigation.md` for the pre-edit investigation and precise authorization policy, and `phase7d-disposable-authorization.draft.json` for the reviewable, deliberately non-authorizing draft manifest.

## Result

GPT structural PASS does not establish scratch ownership. PENDING is an unconditional policy stop in the former diagnostic, not a failed identity predicate. The new diagnostic differentiates structural/evidence failures (REJECTED) from ownership uncertainty (PENDING), and reads bounded signature samples only after exact target selection and GPT structural clearance. Zero content stays unknown. Recognized signatures are positive evidence requiring interpretation; the mask is the union of all sample windows, not proof that a signature overlaps scratch. Cross-sector signatures and unsupported metadata can be missed. This scan never approves ownership or writes.

Identity, topology, uniqueness, capability and protected-device restrictions are unchanged. Only the exact selected AHCI disk receives READ DMA EXT. Windows NVMe, Toshiba and boot USB remain outside the writer. Existing uncertain completion and flush failure handling is unchanged. The legacy physical build now refuses even its prior exact build confirmation; it has no ownership manifest gate and is unsuitable for this task.

## Regression evidence

`phase7d-scratch-ownership-regressions.log`: `tests/Phase7D.ps1 -SkipPriorRegressions` passed all host gates and eight BIOS/UEFI x default/INTx x 512/4096 configurations with four production virtual backends and four exact SHA-256 restoration hashes per case. The prior phase suites were not recursively rerun. Host tests include write bounds, no retry/unknown completion, flush failures, protected block gates, strict identities and duplicate exclusion. Added host evidence tests exercise actual bounded reads for zero scratch, unknown content, filesystem scratch, RAID tail, LVM partition start, backup CRC corruption and invalid ranges. Existing GPT tests include CRC corruption, overlap and metadata boundary rejection.

`phase7d-scratch-ownership-fence.log`: missing authorization, prior exact build confirmation, and wrong identity/topology all refuse legacy physical builds before compilation or I/O. These are refusal tests, not proof of a new runtime manifest implementation. Successful disposable authorization, malformed/stale manifests and fresh run-bound confirmation remain unimplemented and untested. No destructive acceptance candidate is available.

## Read-only diagnostic artifact

`phase7d-scratch-ownership-preflight-build.log`: packaging host gates passed, followed by all 11 packaged UEFI QEMU cases (default, USB keyboard, exact topology, duplicate, wrong serial, absent/clear/overlap/corrupt/mismatched GPT, unknown content and known signatures as configured). COM1 and no-COM1 boots passed. QMP verified zero writes/flushes, zero protected-disk reads and unchanged backing hashes; ordinary input/Enter was ignored. The adjacent artifact manifest records validation PASS. These checks validate this read-only diagnostic, not runtime destructive authorization.

Windows image path:

`build/physical-phase7d-partition-preflight-20261009-223422/seyrix-phase7d-partition-preflight-uefi.img`

SHA-256: `4EFC5A751BF1D31ECDCA4E59CD008EE4D06931DB6D5077165095DA6C6889C6E1`.

The image is a 134217728-byte raw GPT/FAT32 ESP image with x64 UEFI removable-media boot. The artifact manifest, map and complete source snapshot are adjacent. Its manifest is artifact provenance and does not authorize destruction. The separate disposable draft contains null run ID, expiration and candidate/source trust bindings, so it must never be accepted as a runtime grant.

Build: O2, BootCheckpoint=0, PhysicalAuthorizationDiagnostic=true, PhysicalPartitionPreflight=true, PhysicalBootTrace=true, PhysicalStorageWriteTest=false, Phase7D=false; serial=7FEF070A0C0800285881, WWN=absent, controller=0000:02:00.1, port=4. Proposed scratch remains 468861000..468861031, count=32, bytes=16384. **Writes and flushes are not armed by default and cannot be armed in this diagnostic.** Writable callbacks, authorization and confirmation symbols are absent; the command builder rejects every write/flush opcode.

## Physical execution instructions

1. Verify the diagnostic image with `Get-FileHash -LiteralPath '<image path above>' -Algorithm SHA256` against the checksum above.
2. In a user-operated step, write this image to a correctly selected spare USB and boot its x64 UEFI entry. This session did not image a USB or operate physical hardware.
3. Require exact model/serial, capacity, 512-byte geometry, absent WWN, controller/port, FLUSH CACHE EXT and online state; combined PASS and exactly one matching identity.
4. Capture GPT clearance, partition boundaries, bounded signature mask and scratch zero/nonzero result. Neither structural PASS nor mask zero grants ownership. Page Up/Page Down/End review the evidence; ordinary text and Enter cannot initiate disk writes.
5. Power down after the read-only report. Do not use older physical write images. No physical destructive test or write/flush acceptance is claimed.

## Remaining blocker

Approach B requires an implemented and reviewed exact manifest trust anchor, strict validation/freshness/replay policy, fresh deliberate run/digest-bound interaction, immediate identity/uniqueness/layout/ownership rechecks and a bounded retained target grant. Virtual tests must cover successful explicit authorization, invalid/stale/mismatched grants, rejection and zero writes before confirmation, protected hashes and uncertain completion. The current candidate stop remains in force until these pass. Physical signatures have not been independently captured in this session; read-only negative evidence cannot remove the need for that authorization.
