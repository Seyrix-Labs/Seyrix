# Seyrix Phase 7D: physical SATA 4 KiB preparation

2026-10-14, Europe/Belgrade. Base commit `b70e742409a0068d666ede924741747c298a34cd`, branch `work`. Changes remain uncommitted and unmerged.

**Physical execution is blocked.** The inactive reservation remains inactive. The new candidate cannot be armed through input or the production block authorization API. No physical write, executed flush, readback, persistence verification, partition/GPT modification, USB flashing or hardware boot was performed in this session.

## Physical observations and evidence provenance

The user reports a successful read-only preflight on real hardware:

| Observation | Recorded status | Evidence available here |
|---|---|---|
| Patriot identity, serial and AHCI port | PASS, user-reported | Current message; no photograph or raw physical log supplied |
| FLUSH CACHE EXT | PASS, user-reported | Meaning limited to advertised capability by the reviewed preflight implementation |
| Both-GPT structural clearance | PASS, user-reported | Current message; raw metadata/CRCs and complete physical layout not independently captured here |
| Scratch ownership | PENDING | Explicit policy stop remains |
| Physical writes and flushes | NOT ARMED | No executable grant |
| Earlier Toshiba identity mismatch | Consistent with expected safe rejection; event unconfirmed | No event photograph/log supplied |

`phase7d-physical-observations-20261014.json` records these distinctions. Photographs can corroborate displayed fields when supplied, but they are not raw IDENTIFY/GPT captures or complete command logs. No photographic evidence was reviewed here. Machine-captured logs in the artifact bundle are **host/QEMU evidence only**; none is physical-hardware evidence. Historical reports are retained as dated context, not relabelled as fresh evidence.

The physical preflight constructs only IDENTIFY and exact-target READ DMA EXT commands. It excludes write/flush implementations and checks FLUSH CACHE EXT advertisement from IDENTIFY. Therefore its reported FLUSH PASS does not prove an executed physical flush. The user's read-only preflight success is acknowledged; no physical write/readback success is inferred.

### Toshiba investigation

`ata_physical_write_predicates` requires exact model `Patriot Burst`, exact serial `7FEF070A0C0800285881`, geometry, WWN policy and flush capability. AHCI adds the pinned controller/port, online state and uniqueness requirements. A Toshiba inventory row should fail this Patriot predicate. Enumeration names and disk numbers are display labels, never grants.

The new virtual model-mismatch case gives the candidate a Toshiba model while keeping the Patriot serial/geometry; it rejects with no target sector reads, writes or flushes. A separate protected Toshiba fixture receives no block-data reads/writes/flushes. Host tests also cover serial, WWN, geometry, controller/port, changed retained handle, link and duplicate rejection. This supports the expected-safe-rejection interpretation. It cannot establish what happened in the earlier physical event. If the earlier screen instead rejected the actual Patriot or stopped AHCI discovery, retain the exact screen/log before assigning that event a cause. No Toshiba bypass was introduced.

## Reservation review

Reservation `PATRIOT-4K-20261013-PREP-v1` is an off-disk test-plan record, not an on-disk allocation or runtime authority. Its current status records reported structural PASS while retaining ownership PENDING, `firstPhysicalWriteAuthorized=false`, `executableGrant=false`, and `partitionModificationAuthorized=false`. Current instructions supersede the older broad whole-device-authority wording.

Only LBA **468861000..468861007**, eight 512-byte sectors / **4096 bytes**, is a candidate overwrite extent. Byte interval: `[240056832000, 240056836096)`. No other extent or fallback device is permitted. This is 4 KiB aligned.

Previously inventoried Patriot partitions are LBA 2048..2099199 and 2099200..468858879. The first holds Windows EFI boot files. Preserve both partitions and both GPT copies. Those historical ranges support planning; the scanner must validate actual live headers, arrays, CRCs, mirrored layout, usable bounds and partition exclusion. A zero-filled or unpartitioned range is not ownership evidence. Unsupported/orphan/vendor structures and previous users of scratch remain unresolved. No partition, format operation or reservation marker was created.

## Implementation

New build switches are `-Patriot4KCandidate` and `-Patriot4KVerifier`, with `-BootCheckpoint 0 -PhysicalBootTrace`. Mixed modes, writable legacy modes and identity/topology overrides reject. Existing legacy writer fencing remains, and the existing 16 KiB acceptance behavior/pattern is preserved under its original switch.

The 4 KiB profile is `7D-20261014-4K-PREP1`. It pins the existing exact Patriot serial/model, absent WWN, 468862128 sectors, 512-byte sectors, PCI `0000:02:00.1`, port 4 and FLUSH CACHE EXT capability. It shares retained-handle, uniqueness, fresh inventory/IDENTIFY, state and both-GPT/signature checks with existing acceptance code. NVMe, VirtIO and USB disk-command backends remain excluded.

The new candidate engine performs a baseline scratch read/CRC, fresh recheck, **one** eight-sector WRITE DMA EXT, **one** FLUSH CACHE EXT and **one** eight-sector readback with full byte comparison. It has no restoration, extra boundary writes, filesystem mount, formatting or automatic retry. Any write/flush failure stops before further destructive I/O; unknown completion is not success. Existing DMA retention/quarantine and error handling remain in use.

Restrictions are independent: the engine's single-step profile, block-layer exact first/count/length checks, AHCI target/uniqueness submission guard and AHCI command-builder exact LBA/count/4096-byte fence. The packaged production candidate has an additional unconditional inactive-ownership stop before confirmation/arming, omits confirmation routines, and `block_physical_authorize` returns false for this profile. Its engine remains reviewable in the ELF, but physical execution cannot reach it with an authorized target. A host-only compile definition exercises virtual transport behavior in test libraries; the production build script never emits it.

The verifier compiles under the read-only identity/preflight configuration. `acceptance_execute`, block write/flush/authorization, AHCI writable callbacks and confirmation symbols are absent. Command construction permits only IDENTIFY and READ DMA EXT. It performs fresh boot discovery, exact selection, both-GPT/signature clearance and reads the same eight sectors. The initial shared preflight conservatively audits the older 32-sector window as well; this adds read-only clearance, not write extent. It reconstructs all 4096 expected bytes and compares every byte. A match reports **PERSISTENCE INCONCLUSIVE WITHOUT MATCHING SUCCESSFUL RUN COMMITMENT**. No physical write run exists and no run-commitment authority was fabricated.

Pattern seed: ASCII `PATRIOT-4K-20261013-PREP:v1`, FNV-1a seed accumulation followed by xorshift32, selecting ASCII hexadecimal bytes. Expected payload SHA-256: `5d399f8f7b71dd7703665cbd7c2d790691b32d01471cdf2cc1ec09e351c1fd99`; CRC32: `411c632e`. These are expected-pattern values, not observed physical hashes.

## Builds and tests

Final results: **12 host suites PASS; 19 candidate and 19 verifier QEMU cases PASS (39 boots); zero QEMU destructive operations.** Both images pass required/forbidden symbol fences and structural/negative image controls.

| Artifact | Full-file SHA-256 | Size |
|---|---|---:|
| Blocked candidate (`candidate/seyrix-usb.img`) | `b3d388ba36b4d44e4f585e467fb67ebf40b0816f8e6577f62df269cc3832afe2` | 134217728 bytes |
| Read-only verifier (`verifier/seyrix-usb.img`) | `0b2c9a08c5b8d7606be93b871558b8f16bd4a506a3b293e15d18cdedaaa7bd6a` | 134217728 bytes |

Canonical retained build: `/workspace/Seyrix/build/patriot-4k-preparation-20261014-063812`.

Canonical artifact directory, image hashes and final counts are recorded in the adjacent `manifest.json` and `SHA256SUMS`. Each raw UEFI GPT/FAT32 image is 134217728 bytes. The bundle includes both image files, kernel ELFs/maps, compiled profile, reservation, exact retained source snapshot, patch, payload, test results and serial/QMP evidence. `scripts/New-Patriot4KPreparationImages.ps1` builds and tests a retained source snapshot; it writes regular files only and has no flashing or physical-execution step.

Host suites: Patriot4KHost, Patriot4KAhciHost, Patriot4KVerifyHost, Patriot4KFence; existing PhysicalAcceptanceHost, AhciAcceptanceHost, PhysicalOwnershipFence, PhysicalAcceptanceFence, PartitionPreflightHost, StorageHost, AhciHost and PowerSyncHost. Exact status is in the result manifest/logs.

Coverage includes 4 KiB/end-exclusive bounds and invalid counts/lengths, independent AHCI construction fences, disarmed/protected-target refusal, one virtual transfer/flush/readback, baseline/readback failure, uncertain write, flush failure, changing recheck and no retry/restoration. The verifier host suite independently flips each of all 4096 bytes and requires rejection. Its test library links no write/flush implementation. Existing production transport/GPT suites cover completion errors, IRQ timeouts, DMA cleanup, CRC corruption, partition/metadata overlap and storage safety regressions. The legacy acceptance tests continue to expect six transfers; they do not imply this candidate writes 16 KiB.

Packaged UEFI QEMU cases for each new mode: clear GPT, wrong serial, WWN, port, controller, capacity, Toshiba model, duplicate identity, absent GPT, partition overlap, corrupt backup, mismatched GPT copies, recognized signatures, GPT/cross-sector signatures, unknown scratch content, independently seeded expected bytes, final-byte mismatch and USB-only keyboard. Every boot requires zero write/flush counters for target, Toshiba, NVMe and boot media, unchanged backing files and boot image; protected disks have zero block-data reads. Identity/topology failures also require zero target data reads. Typed legacy/stale destructive text cannot arm. A separate verifier process checks pre-seeded virtual bytes after loss of volatile state, still reporting INCONCLUSIVE. Virtual fixture population is not a physical-write simulation or persistence claim.

Large sparse fixture evidence uses SHA-256 over allocated extents with extent offsets and file length; this is explicitly an extent fingerprint, not a full 240 GB logical-file hash. Image and small protected-fixture hashes are full-file SHA-256. Exact boot-file contents, GPT/FAT32 structure and corruption negative controls pass for both images. No physical device paths are used.

Development harness failures were corrected: sandboxed TCP sockets were replaced by QMP stdio; NVMe received a separate protected backing file to avoid conflicting file locks; stdio buffering was disabled to avoid false readiness timeouts. A capacity-mismatch case intentionally skips GPT fixture creation because identity rejection must precede sector reads. These initial failures are not physical storage results. Final evidence is the complete canonical packaging run, not partial earlier runs. The broader recursive Phase7D BIOS/UEFI transport matrix was not rerun; targeted suites above were run for these changes.

## Physical execution instructions and remaining risks

**Do not execute a physical write with these artifacts.** No phrase, manifest edit or approval text can activate the packaged candidate. Future activation requires a separately implemented, reviewed and tested grant mechanism plus the user's explicit approval; approval alone does not change this binary. Do not use the old 16 KiB acceptance or legacy writer images.

For an independently approved read-only evidence boot, hash-match the verifier against `SHA256SUMS`. Select already prepared, known boot media through the x64 UEFI boot menu. This session does not flash media. With power off, disconnect the Windows NVMe and Toshiba; verify the boot USB identity separately. The Patriot's Windows EFI partition must remain intact. AHCI discovery can reset/claim the controller even in read-only mode, so boot standalone rather than alongside another OS. Capture complete screens and, where available, serial logs with boot ID and image hash. Stop if any exact identity, uniqueness, topology, GPT or signature check fails. A verifier byte match before a successful approved write run remains INCONCLUSIVE.

Before any future first write: capture fresh exact IDENTIFY/controller/port/capability evidence and both GPT copies/partition/metadata ranges; establish exclusive ownership of this exact eight-sector range through the verification boot; bind the reviewed image/source/grant, run ID and expiration, expected payload and layout evidence to a concrete approval. Reject stale/replayed/mismatched authority. Preserve the protected-device exclusions and immediate rechecks. Record actual command status, transferred bytes, CRC/SHA, mismatch index/bytes and DMA state. After an uncertain command, stop without retry/restoration or further destructive commands; retain/quarantine DMA and require quiescence before diagnostic work or power changes.

A future read-only verifier must receive independently captured evidence of that exact successful write/flush/readback run and a distinct reboot. The fixed preparation pattern alone cannot distinguish an old run, a pre-seeded fixture or a new run. The current verifier deliberately leaves persistence inconclusive. Orderly reboot persistence would not prove sudden-power-loss durability or hardware flush honesty.

Unresolved: physical photograph/log provenance and exact boot-image hash; fresh raw GPT/signature/baseline evidence; scratch ownership; executable grant/freshness/replay/approval implementation; run commitment; physical firmware/IRQ/DMA/coherency/flush behavior. PCI vendor/device values are checked against freshly discovered controller state but no new physical vendor/device observation was supplied. None of these is resolved by host/QEMU PASS. Physical write, executed flush, readback and reboot persistence remain **NOT RUN / NOT AUTHORIZED**. Work stops after implementation, testing and reporting; no merge or physical action follows.

## Final safety review and Git retention

See [the final pre-execution safety review](phase7d-final-preexecution-review.md) for the additional production-engine/block/AHCI host integration coverage, connected-Toshiba investigation, concise checklist and unresolved blockers. The complete original bundle/checksums are now retained unchanged under [artifacts/phase7d-4k-20261014](../artifacts/phase7d-4k-20261014/README.md). The original compiled production sources and image hashes are unchanged. Source, tests and documentation are retained in a local commit on branch `work`; the uncommitted status above is historical. No physical execution or merge follows.

## Run-bound continuation from 7eed3ac

The original preparation images and evidence above remain historical and unchanged. New activation and commitment mechanisms, distinct fixture profiles, independent approval tooling, additional tests and exact future execution instructions are documented in [phase7d-runbound-activation.md](phase7d-runbound-activation.md). The earlier statement that activation was unimplemented describes the original preparation, not the new opt-in run-bound profile. The original `Patriot4KCandidate` stays unarmable. No physical boot, arming, write, flush, readback or persistence success is authorized or performed by this continuation.
