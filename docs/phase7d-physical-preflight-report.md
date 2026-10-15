# Phase 7D physical write and flush: read-only preflight stop

2026-10-09, Europe/Budapest. No physical write, flush, USB imaging or hardware boot was performed. The requested safety stop applies: physical raw partition metadata is unreadable from this process, and the proposed scratch range has no established reservation. A separate read-only preflight image was produced. **No destructive acceptance candidate is approved or armed.**

## Baseline and target

The retained working authorization image is `build/physical-phase7d-optimized-auth-diagnostic-20261009-213904/seyrix-phase7d-optimized-auth-diagnostic-uefi.img`, SHA-256 `71B1A9CF2EFB943D88E4BD97A820A7938463CE1CEBBCC5642CEBA86491FA5E19`. Its manifest and retained QEMU evidence were inspected. The successful physical identity report is supplied by the user; no new physical boot is claimed.

The new image retains the current O2 framebuffer console, RAM history, dirty-cell rendering, wrapping, PS2/USB scrollback, early console initialization before AHCI discovery, delay-free progress/checkpoint reporting and IRQ-enabled review idle. Existing workspace changes were preserved. No console or storage architecture rollback was made.

Exact selection remains AHCI/SATA, `Patriot Burst`, serial `7FEF070A0C0800285881`, 468862128 sectors, 512-byte sectors, WWN absent, FLUSH CACHE EXT advertised, PCI `0000:02:00.1`, port 4. The shared production identity/state/capability/topology and conservative uniqueness helpers remain in use. Duplicate identities are rejected even on another port. Capability rows describe production availability; they do not mean writes are armed.

## Current physical layout evidence

`scripts/Get-PatriotPartitionPreflight.ps1` uses Windows read-only disk/partition queries and a read-only raw file handle. It resolves the exact unique model and serial, checks SATA/capacity/sector geometry, and never changes disk state or opens a write handle. Capture: `build/patriot-readonly-windows-layout.json` (also copied into the final artifact directory).

| Item | First LBA | Last LBA | Proposed scratch overlap |
|---|---:|---:|---|
| GPT system partition | 2048 | 2099199 | No, per Windows enumeration |
| GPT basic partition | 2099200 | 468858879 | No, per Windows enumeration |
| Proposed scratch, 32 sectors / 16384 bytes | 468861000 | 468861031 | Within reported capacity |

Capacity is 240057409536 bytes; final disk LBA is 468862127. The scratch starts at byte offset 240056832000 and ends at byte offset 240056848383 inclusive. These are calculations, not reservation approval. For a conventional 128-entry/128-byte GPT, backup array/header would occupy 468862095..468862127, outside scratch; the actual raw header locations and lengths must be validated rather than assumed.

Opening `\\.\PhysicalDrive1` for `FileAccess.Read` failed with access denied. Consequently neither physical GPT copy, entry arrays, CRCs nor metadata ownership was verified here. Windows enumeration cannot prove absence of orphan filesystem, RAID, volume-manager, vendor or other metadata in unpartitioned space. **Physical scratch audit: PENDING.** No alternative range was selected.

## Source audit and diagnostic design

The existing GPT scanner checks the protective MBR, rejects hybrid/legacy MBR layouts, validates both header CRCs and mirrored metadata, checks array CRCs and equality, bounds usable and metadata ranges, validates partition bounds/overlap/GUID uniqueness and names, and rejects unsupported table limits. Missing GPT is not treated as safe blank space. It supports at most 16 published partitions and 16 KiB entry arrays; excess/ambiguous layouts fail closed.

The old `SEYRIX_PHYSICAL_WRITE` build bypasses `gpt_scan` and its successful scratch routine restores original sectors. It therefore cannot serve as the requested partition-audited reboot persistence acceptance image. It was not rebuilt or reused. The older image at `build/physical-phase7d/seyrix-patriot-burst-write-acceptance-uefi.img` remains SHA-256 `EDA05B76643AEDCFAE77C00F826DC50B6FBE4BE14187C28FB7847BC995BD06CF`.

The separate `PhysicalPartitionPreflight` switch requires the isolated exact-pinned authorization diagnostic configuration. Its ATA submission guard permits IDENTIFY and, only for the unique exact target, READ DMA EXT. The AHCI command builder independently rejects every write/flush opcode. Write, flush, destructive authorization, confirmation, NVMe, VirtIO and USB storage-command symbols are excluded and checked in the packaged kernel map. The USB keyboard and boot loader remain available, but Seyrix does not initialize USB disk I/O.

`gpt_scratch_audit` executes the existing complete GPT validation under its serialized scanner ownership, rejects parents and non-512 geometry, checks scratch count/overflow/capacity, requires the range inside validated GPT usable LBAs, and rejects partition intersections. Metadata is outside the validated usable range. It returns structural clearance only; even structural PASS leaves scratch approval PENDING until metadata ownership and an explicit reservation are established. GPT result codes are 0 OK, 1 NONE, 2 INVALID, 3 IO, 4 LIMIT. Any nonzero code rejects clearance. The visible report always ends with writes/flushes unarmed and no confirmation or acceptance mode.

Read errors use the existing IRQ-only completion, timeout, port/controller isolation and DMA retention logic. The diagnostic never retries destructively, restores sectors, changes scratch bounds, or falls back to another disk. Production `BLOCK_WRITE_UNKNOWN` handling and no-automatic-retry behavior are unchanged.

## Artifact

Absolute Windows image path:

`build/physical-phase7d-partition-preflight-20261009-220721/seyrix-phase7d-partition-preflight-uefi.img`

SHA-256: `F0F3693D81B0746D34DD7F2DC1D64E84BF0F3DB819EBBE5C5F0A4155FA3046CD`.

Size: 134217728 bytes, x64 UEFI raw GPT/FAT32 ESP. `manifest.json`, image `.sha256`, `kernel.map`, source snapshot, packaged-image QEMU serial logs, block statistics, review screenshots and COM1/no-COM1 boot evidence are stored beside it. This is a read-only preflight deliverable, not the requested destructive acceptance candidate.

## Validation scope

`tests/Phase7D.ps1 -SkipPriorRegressions` passed its host gates and all eight BIOS/UEFI × default/INTx × 512/4096 matrices across four virtual backends, with exact restoration hashes. Evidence: `phase7d-preflight-regressions.log`. SATA is 512 bytes in both matrix sector configurations, as specified by that existing test. Prior phase suites were not recursively rerun.

Host GPT tests now cover structural clearance, partition-edge overlap, primary/backup metadata exclusion, capacity/overflow, zero count, invalid metadata and non-512 geometry. `tests/PartitionPreflightHost.ps1` checks all 256 ATA opcodes: only IDENTIFY and READ DMA EXT build successfully, and all write/flush opcodes fail. Evidence: `phase7d-preflight-opcode-host.log`. The production AHCI host tests also pass after the final command-builder change: `phase7d-preflight-final-ahci-host.log`.

The packaged raw UEFI image is exercised with default topology, USB keyboard, exact topology, duplicate identity and serial mismatch, plus exact-topology valid-clear, overlapping and corrupt-backup-GPT fixtures. Tests require the correct clearance/rejection, zero writes/flushes, zero protected-disk block reads, no target reads when identity/uniqueness/topology fails, unchanged backing hashes, ignored ordinary input/Enter, keyboard navigation and IRQ-enabled HLT. Synthetic fixture preparation writes only disposable qcow2 virtual disks before boot. A clear synthetic GPT does not establish the physical disk layout. Image packaging also validates ESP/boot-file contents and negative corruption controls.

## Physical read-only procedure

1. Verify the image SHA-256 with `Get-FileHash -LiteralPath '<absolute image path above>' -Algorithm SHA256`; use only the hash above.
2. In a separate user-operated step, image a spare disposable USB using a raw-image writer, carefully selecting its destination. This session does not perform USB imaging.
3. Boot that USB through the target PC's x64 UEFI boot menu. Wait for the early console progress and `PREFLIGHT COMPLETE -- ZERO WRITE/FLUSH; NO CONFIRMATION OR ACCEPTANCE MODE`.
4. Record exact Patriot model/serial, geometry, absent WWN, FLUSH CACHE EXT capability, PCI/port and state rows; require complete match count 1 and combined PASS. Toshiba must fail selection; NVMe has no backend in this diagnostic.
5. Record GPT result, partition boundaries and clearance result using photos or serial output. Review with Page Up/Page Down/End. Typing or Enter cannot arm this image.
6. Even if structural clearance passes, scratch approval remains PENDING. Power down after evidence capture. Do not run either older destructive image. Reconcile both physical GPT copies and establish ownership/reservation before preparing a write candidate.

No physical destructive execution procedure is enabled: do not attempt writes using this artifact. A future candidate must add the explicit non-accidental confirmation gate, immediate identity/state/layout recheck, recorded originals/checksums, deterministic bounded multi-size writes, confirmed flush/readback, stop on uncertainty, and a committed persistence protocol before hardware acceptance can proceed.

## Separate persistence verification procedure and limits

No test pattern was committed, and no reboot verification mode/state was created because the pre-write stop applies. **Persistence is INCONCLUSIVE / NOT RUN.** Booting this preflight image again checks identity/layout only; it cannot verify persistence.

The future protocol must bind a unique run ID, exact identity/topology, scratch bounds, pattern version and expected checksum to metadata that survives reboot without writing protected disks. The write stage must report a completed commitment after write/flush/readback. A separate read-only verifier must require that matching run commitment, re-identify and read the same sectors, and compare all bytes and checksums without writing/restoring. Missing or inconsistent commitment must report INCONCLUSIVE; matching an old deterministic pattern alone must not yield PASS. This is a design requirement, not an implemented or tested mechanism.

## Completion status and remaining physical risks

| Criterion | Status |
|---|---|
| Exact physical identity | Previously verified per supplied physical report; rechecked in packaged QEMU candidate; new physical boot NOT RUN |
| Physical scratch range audit | PENDING: raw metadata denied and reservation unproven |
| Confirmation safety | PASS for preflight: confirmation absent, writes impossible; destructive gate NOT IMPLEMENTED here |
| AHCI QEMU writes | PASS existing Phase 7D transport regression; disabled in this physical artifact |
| AHCI QEMU flushes | PASS existing Phase 7D transport regression; disabled in this physical artifact |
| QEMU readback | PASS existing Phase 7D transport regression and GPT reads in preflight |
| QEMU reboot persistence | NOT RUN / INCONCLUSIVE; no committed acceptance pattern |
| Protected-device isolation | PASS packaged preflight QEMU zero writes/flushes, zero protected reads and unchanged backing hashes |
| Physical write/flush acceptance | PENDING; no hardware execution |

Remaining risks include unknown physical metadata, unreserved scratch ownership, layout/device changes between observations, actual firmware/IRQ/DMA/reset behavior differing from QEMU, hardware flush honesty and power-loss durability, and the earlier intermittent physical black screen whose root cause remains unconfirmed. AHCI discovery can use controller ownership/reset/link recovery even though it issues no disk writes; run the diagnostic as a standalone boot rather than alongside a running OS. QEMU zero-I/O evidence and host tests do not prove physical behavior. USB imaging itself destroys the selected USB destination and is deliberately outside this session. No physical Phase 7D write acceptance is claimed.

## 2026-10-14 continuation

The user reports successful physical read-only preflight: Patriot identity/serial/AHCI port PASS, FLUSH CACHE EXT PASS, GPT structural clearance PASS. Scratch ownership remains PENDING and physical writes/flushes NOT ARMED. No photos or machine-captured physical logs were supplied in this continuation; the reviewed preflight establishes advertised flush capability, not executed flush success. The earlier Toshiba mismatch is consistent with exact-target rejection, but its event evidence is unavailable.

See [the 4 KiB engineering report](phase7d-4k-engineering-report.md) and [the provenance record](phase7d-physical-observations-20261014.json) for the separate blocked 4 KiB candidate, read-only verifier, regression evidence and remaining risks. The off-disk reservation remains inactive. Physical write/readback/persistence are NOT RUN; no prior 16 KiB image is approved for this task. Fresh clearance, ownership and separate explicit approval are still required; the preparation binary cannot be armed.
