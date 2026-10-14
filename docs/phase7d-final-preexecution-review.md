# Phase 7D final pre-execution safety review

2026-10-14, Europe/Belgrade. **Disposition: NO-GO for physical writes.** The preparation candidate cannot be armed, even after entering approval text. This review performs no physical I/O and authorizes none. No merge or push is performed.

## Reviewed subject and preserved evidence

The immutable original bundle is now retained in Git under [`artifacts/phase7d-4k-20261014`](../artifacts/phase7d-4k-20261014/README.md), alongside its original manifest, checksums, report and verification receipt. Archive SHA-256: `e09fd420211c8c89f12b933e7b4db3c5900a231faa3ca07848c7f2057d0822af`. Its embedded patch SHA-256 is `080255fccc0d8ea6bd9c4bbe41a059e7ceedf10353f643ccf2334c1cf19c54e4`, based on `b70e742409a0068d666ede924741747c298a34cd`. The original bundle is not regenerated or relabelled. Its historical report's “uncommitted” statement describes that preparation session; the current source, tests, reservation and documentation are retained by a local commit on branch `work`.

Every current kernel source file and `scripts/Build.ps1` matches the original compiled-source snapshot byte-for-byte. New work adds test coverage and documentation; it does not change production safety gates or either tested image. Supplemental evidence is retained separately under `artifacts/phase7d-4k-20261014/review/`.

| Property | Review conclusion and evidence |
|---|---|
| Exact identity and extent | Exact Patriot Burst / `7FEF070A0C0800285881`, absent WWN, 468862128 × 512-byte geometry, `0000:02:00.1` port 4, unique retained handle. Engine, block, AHCI submission and independent command builder constrain writes to LBA **468861000..468861007**, eight sectors / 4096 bytes. Disk numbers and enumeration labels do not grant access. |
| GPT/partition exclusion | `gpt_scratch_inspect` calls complete reciprocal GPT/array/CRC validation and usable-bound/partition-intersection checks. Any failure rejects. Independent block and command-builder fences prohibit other write LBAs. Current preparation cannot authorize any LBA. |
| Ownership and approval | Off-disk reservation remains inactive; `firstPhysicalWriteAuthorized=false`, `executableGrant=false`. Candidate entry stops before arming; production `block_physical_authorize` returns false. Confirmation routines are excluded. Freshness/replay/approval activation is **not implemented**; approval text alone cannot activate this binary. |
| Protected drives/USB | Block operations require the retained authorized target. AHCI rechecks exact identity and uniqueness at submission. NVMe, VirtIO and USB storage-command backends and ordinary shell are absent. Connected Toshiba gets IDENTIFY, but no block-data reads/writes/flushes. Bootloader reads boot USB; that is not a kernel disk-write grant. |
| Read-only verifier | Write/flush/authorization, destructive engine, AHCI writable callbacks and confirmation symbols absent from the actual verifier map. Command builder accepts only IDENTIFY/read; exhaustive 256-opcode host test rejects write/flush opcodes. Matching bytes remain INCONCLUSIVE without a matching successful-run commitment. |
| Timeout/uncertain outcome | Engine issues one step and stops on any error. Submitted write/flush failures become `BLOCK_WRITE_UNKNOWN`; timeout/error marks port failed and block offline, retaining DMA. No retry loop, restoration or automatic reboot follows. Integration tests observe one submission and refusal of a manually repeated engine invocation on a failed port. |
| Windows boot partitions | No physical partition/GPT change occurred. Previously observed Patriot ESP 2048..2099199 and Basic partition 2099200..468858879 remain outside the candidate extent. This is source/virtual evidence of exclusion, **not a newly captured physical partition hash**. Fresh actual layout evidence is required before any future write. |

Impact if these boundaries failed would be high: kernel storage I/O can irreversibly damage boot/data sectors. Protection is useful but partial for eventual hardware execution. Tests do not validate a future activation mechanism or real hardware write/flush behavior. Reverting preparation code is straightforward while no physical write has occurred; reverting source would not recover overwritten disk data.

## Success coverage and limits

The earlier `Patriot4KHost` suite already exercised successful engine/block I/O through memory callbacks; it was not refusal-only. Its new AHCI-specific fixture and packaged QEMU candidate were refusal-only, leaving a composition gap.

Added `Patriot4KSuccessHost`: **27 passing host-model cases**, nine scenarios across INTx/MSI/MSI-X, through the real `acceptance_execute → block_write/block_flush/block_read → AHCI bounce/submission/command-builder → IRQ completion` chain. The connected Toshiba is identified independently and remains outside the target. Successful cases require exactly one 4096-byte write, one flush and one readback, correct order, status `BLOCK_OK`, equality of every byte and expected CRC32. Fault cases cover write/flush timeouts, error FIS, short write DMA, readback error, final-byte mismatch and changed identity before write. Unknown write/flush classification, no further destructive commands and failed-port no-retry behavior are asserted.

MMIO, DMA, IRQs, scheduler and disk bytes are host models. GPT/signature clearance in this integration fixture is stubbed; the real GPT scanner/exclusion and signatures are covered separately by StorageHost and the preserved packaged QEMU corruption/overlap cases. The host-only authorization definition is emitted only by test-library scripts, never by `Build.ps1`. **This is virtual success-path coverage, not physical write success.**

Eleven existing/new host and fence suites were rerun successfully in this review, in addition to the new integration suite. Eight targeted packaged QEMU cases across nine boots were rerun against the original image hashes: connected-Toshiba clear/model-mismatch/duplicate rejection; verifier clear/pre-seeded-match/fresh-boot/final-byte-mismatch/model/duplicate. All require zero writes/flushes, zero protected block-data reads and unchanged backing/image hashes. The original 38 cases/39 boots remain preserved; the disabled production writer's QEMU success path is not claimed. Any future executable grant must receive its own complete virtual success/failure and approval/freshness testing before hardware execution.

## Toshiba investigation without disconnection assumptions

The new host model and QEMU fixtures **include** the Toshiba. Original and fresh QEMU serial output show `TOSHIBA HDWD120` / `TOSHIBA-PROTECTED` on another live AHCI port alongside the Patriot. A Toshiba row failing the exact Patriot predicate is expected safe rejection, not evidence that the drive was absent. Whole inventory is refreshed, including Toshiba IDENTIFY; a changed, failed or incompletely discovered companion can independently make the conservative inventory gate refuse.

No photograph or physical serial log of the earlier event is available. We cannot decide whether it was merely the Toshiba row's expected FAIL, an incomplete inventory/device-state failure, or a Patriot rejection. Actual physical disconnection, current companion health and the earlier image hash are unconfirmed. Do not remove a mismatch check or choose Toshiba to make preflight pass.

## Concise physical execution checklist — blocked

1. Verify the exact image/source/profile and checksums; exclude all old 16 KiB/legacy writer images. The retained preparation writer is unarmable.
2. While powered off, inventory actual Patriot, Windows NVMe, Toshiba and boot USB connections and roles. Record any deliberately disconnected drive; never infer disconnection from an absent row or failed predicate. Prefer disconnecting protected data drives for a future standalone test, but logical isolation must still hold if connected.
3. Run fresh **read-only** preflight on known boot media: unique exact Patriot identity/topology/WWN/geometry/flush capability; both actual GPT copies/arrays/CRCs; all partition/metadata ranges; exact eight-sector scratch exclusion/signatures and baseline bytes/hash. Preserve the Windows ESP and all partitions. Advertised flush capability is not executed flush evidence.
4. **STOP:** establish exclusive ownership of LBA 468861000..468861007, then implement/review/test a separately bound executable grant with run ID, expiry/replay rejection and immediate rechecks. Obtain explicit operator approval naming that exact reviewed image/identity/extent. None of these activation steps is authorized by this review.
5. Only in that future separately approved run: one eight-sector write, one flush, one complete readback; capture statuses, transferred bytes, hashes and byte equality off disk. Any error/uncertainty stops without retry or restoration; require DMA quiescence before power changes.
6. Capture the matching successful-run commitment and a distinct reboot, then use the separate read-only verifier. Require identical target/extent/payload and zero write/flush activity. Current verifier always leaves causal persistence INCONCLUSIVE; no sudden-power-loss durability claim is justified.

**Unresolved blockers:** fresh machine-captured physical identity/GPT/baseline evidence; scratch ownership; implemented and tested run-bound approval/activation/freshness/replay policy; matching successful-run commitment/persistence protocol. The earlier Toshiba event remains unconfirmed. Real write/flush/IRQ/DMA/coherency/flush-honesty behavior is untested. Current artifacts remain NOT ARMED; physical write, flush, readback and persistence remain NOT RUN.

A source-backed engineering review was completed. The optional patch-risk skill's shared artifact-storage resource, schema and validator were unavailable in this environment; no schema-validated formal risk assessment or automatic merge eligibility is claimed.

## Run-bound continuation from 7eed3ac

The original preparation images and evidence above remain historical and unchanged. New activation and commitment mechanisms, distinct fixture profiles, independent approval tooling, additional tests and exact future execution instructions are documented in [phase7d-runbound-activation.md](phase7d-runbound-activation.md). The earlier statement that activation was unimplemented describes the original preparation, not the new opt-in run-bound profile. The original `Patriot4KCandidate` stays unarmable. No physical boot, arming, write, flush, readback or persistence success is authorized or performed by this continuation.
