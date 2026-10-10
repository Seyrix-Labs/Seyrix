# Phase 7D scratch ownership investigation

2026-10-09, Europe/Budapest. No physical write or flush is authorized by this investigation.

## Cause and evidence

In `ahci_authorization_report`, the PENDING message is printed unconditionally after `gpt_scratch_audit`. There is no ownership predicate that could become true: GPT_OK only establishes structural clearance. It is therefore not an identity failure, CRC failure, or evidence that a partition overlaps scratch. The supplied physical report establishes GPT structural PASS and exact identity PASS, but does not include raw sectors or an ownership reservation.

`gpt_scratch_audit` checks overflow by requiring count <= blocks-first before computing first+count-1. For first=468861000 and count=32, last=468861031 and bytes=16384. The final drive LBA is 468862127. GPT validation checks both header CRCs, reciprocal header positions, matching disk GUID/usable boundaries/array shape and CRC, equal entry arrays, bounded array placement, partition GUIDs, usable boundaries and nonoverlap. Scratch must lie within validated usable space and outside every active partition. This excludes the MBR, headers and both arrays. Zero type GUID means an unused GPT entry, as specified by GPT; it does not prove that corresponding unallocated sectors are unused by other software.

The supplied structural PASS is consistent with Windows partition enumeration (2048..2099199 and 2099200..468858879), but this session has not independently inspected physical sector contents. Conventional backup GPT placement is outside scratch, but actual placement is validated by the scanner rather than assumed. Physical filesystem, RAID, LVM, vendor and orphan signatures remain unobserved here. A bounded read-only scan provides positive signature/nonzero evidence; neither zero sectors nor absent recognized signatures proves ownership. This uncertainty is genuine, not an overly restrictive CRC policy.

## Explicit ownership policy

Approach A requires an independently documented reservation made by the storage owner, bound to this exact disk and interval, plus current structural and metadata validation. Read-only negative signature evidence alone never supplies that reservation. No such reservation was supplied.

Recommend Approach B: explicit disposable-disk ownership, with permission limited to overwriting 468861000..468861031. The user's disposability statement authorizes designing this policy, but is not runtime confirmation. Known metadata or partition overlap must still reject the interval. Unknown historical ownership may be accepted only under a separately validated disposable authorization and fresh deliberate confirmation. Whole-disk ownership never grants whole-disk I/O.

The reviewable authorization manifest must contain schema/test version, exact AHCI model/serial, absent WWN, 468862128 blocks, 512-byte sectors, controller 0000:02:00.1, port 4, match count 1, ownership mode, first/count/last, operation (two patterns, flush/readback, restore only after unambiguous success), unique run ID, expiration and candidate/source digest. It must explicitly acknowledge permanent loss of selected sectors if completion or restoration fails. A SHA-256 binds exact canonical manifest bytes into the candidate; it is integrity binding, not authentication. A detached reviewed signature or a reviewed embedded digest establishes the trust anchor. Unknown fields, duplicate keys, malformed identities, arithmetic mismatch, unsupported versions, stale time/run IDs and digest mismatch reject authorization.

Before confirmation, rediscover all devices, require exactly one exact identity, re-IDENTIFY and check current topology/capabilities/state, rerun both GPT copies and metadata inspection, and display the manifest digest, run ID, exact operation and LBAs. A dedicated confirmation event must discard queued shell input, require deliberate fresh interaction, have no default/timeout approval, and bind the run ID/digest. Repeat identity, uniqueness, bounds and ownership checks immediately after confirmation. Bind the writer to a retained exact root handle and interval; no fallback. Stop on uncertain completion, disappearance, reset, DMA errors or flush failure; preserve BLOCK_WRITE_UNKNOWN and never attempt recovery/restoration writes after ambiguity.

## Smallest defensible correction and remaining blocker

The implementation adds bounded read-only signature evidence, distinguishes structural rejection from ownership PENDING, and blocks rebuilding the legacy physical writer, which lacks this manifest/ownership gate. It does not turn unknown ownership into PASS. No destructive candidate is produced: runtime manifest validation, replay/expiry handling with trustworthy time, dedicated run-bound confirmation and complete authorization QEMU tests are a specific remaining blocker. The manifest accompanying a read-only diagnostic describes the artifact; it grants no destructive authorization.

Old destructive images do not gain this fence retroactively and must not be used. No physical acceptance is claimed. Host/QEMU evidence and artifact details are recorded separately after verification.
