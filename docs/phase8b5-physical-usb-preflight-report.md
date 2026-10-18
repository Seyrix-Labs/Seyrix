# Phase 8B.5 Physical USB Storage Read-Only Preflight Report

**Report state:** Phase 8B.5 implementation and the requested software regression campaign are complete on this branch. This report does not certify physical hardware identity or authorize physical execution.

**Branch:** `phase8b5-physical-usb-preflight`

**Verified base:** `1ecc08cd220d925659ed86875f98121aefe8b048` (`phase8b4-usb-fault-hardening`)

**Source commit:** included in the verified Phase 8B.5 branch history; see the branch HEAD for its full SHA.

**Regression environment:** isolated temporary workspace; the original build diagnostics and untracked Phase 8A artifacts were preserved.

**Physical execution:** `NOT RUN`
**Physical writes:** none

## Summary

Phase 8B.5 adds an isolated USB storage inventory and read-only preflight profile. It uses the existing xHCI and USB Mass Storage BOT transport, keeps devices outside the block registry, and only permits bounded read-only SCSI commands. An inventory-only image cannot select a target for media reads. A target-specific image requires an operator-reviewed VPD 0x83 LU identifier together with USB VID/PID, exact SCSI INQUIRY fields, and the expected geometry. If the identity pin is absent, duplicated, or no longer matches at revalidation, the code does not run target-specific geometry, sector, or partition reads.

The host identity/geometry/partition suite passed. The Phase 8B.5 QEMU inventory matrix passed all 12 boots; each disposable image's whole-file SHA-256 remained unchanged and QMP reported zero write operations, write bytes, or flush operations. QEMU did not provide a unique LU designator for the intended HDD, so target-specific reads remain `NOT_TESTED_IDENTITY_INSUFFICIENT`. These results validate inventory-only fail-closed behavior and are not physical hardware results.

The outstanding software regressions also passed: Phase 8B.2 (11/11), Phase 8B.3 (18/18), Phase 8B.4 (8/8), storage, USB, FAT32, partition preflight, NVMe/AHCI, VFS, and production smoke checks. The Phase 7C2 wrapper stopped in the isolated copy because its Limine checkout lacked tracked files; the 13 completed scenarios passed, the missing files were restored only in that temporary copy, and the remaining raw UEFI case passed independently. All 14 per-case result files report PASS. No physical USB or raw host storage was used.

## Architecture and source changes

The dedicated build is selected with:

```powershell
.\scripts\Build.ps1 -UsbStoragePhysicalPreflight -BootCheckpoint 0
```

The build uses a positive source allowlist in `scripts/Build.ps1`. It includes the boot/runtime, console and serial diagnostics, PCI/ACPI, xHCI, USB BOT, and the new preflight code. It excludes the generic block layer, existing GPT/MBR scanners and publishers, VFS and filesystem code, NVMe/AHCI/VirtIO storage initialization, Phase 7D authorization, the experimental writer, and the reboot verifier.

The dedicated `main.c` branch initializes USB and runs inventory/preflight only. It does not initialize writable storage, register a block device, initialize VFS/filesystems, mount a filesystem, or invoke repair code. The inert Limine module is exactly 64 zero bytes. The profile's PIT tick path does not invoke storage-driver tick routines.

The new preflight parser and report logic live in `kernel/drivers/usb/usb_preflight.c`, `kernel/drivers/usb/usb_preflight_support.c`, and `kernel/include/seyrix/usb_preflight.h`. xHCI inventory, descriptor snapshotting, topology checks, pin matching, and pre-read revalidation are integrated in `xhci.c` and `xhci_device.c`. BOT command filtering and bounded read transfers are integrated in `usb_storage.c`. Tests and build integration were added to `tests/UsbTopology.ps1`, `tests/usb_storage_host.c`, `tests/usb_preflight_host.c`, `tests/UsbStoragePhysicalPreflightHost.ps1`, `tests/usb_preflight_qemu_fixture.py`, and `tests/UsbStoragePhysicalPreflightQemu.ps1`.

The target profile uses the observed exact capacity `160041885696` bytes, `312581808` logical blocks, and 512-byte logical sectors as candidate filters. It does not invent a Hitachi USB VID/PID, SCSI INQUIRY fingerprint, or VPD 0x83 identifier. The earlier bridge serial `0123456789ABCDEF` is explicitly treated as potentially synthetic or duplicated; `usbN`, enumeration order, host disk numbers, and drive letters are not selection keys.

## Identity and selection policy

An inventory-only build reports all discovered mass-storage devices and their available controller PCI location, root-port/hub route, USB descriptors, SCSI INQUIRY, LUN 0, geometry, removable flag, and VPD 0x80/0x83 results. Its compiled identity pin is empty. It reports target geometry, partition inspection, and target reads as `NOT_TESTED`.

The pinned profile requires the exact observed VPD 0x83 NAA, EUI, or 16-byte SCSI-name LU identifier; decimal USB VID/PID; and exact SCSI INQUIRY vendor, product, and revision. Before a target-specific read, the runtime requires the pin to match exactly one current candidate with the expected geometry, checks for identifier duplication among discovered devices, and revalidates the device descriptor bytes, complete storage configuration descriptor, serial string if present, inquiry, READ CAPACITY result, VPD data, and compiled pins. USB serial is corroborative only. USB and SCSI values may be bridge-reported and must be correlated with the separate Windows-side inventory and manual review described in the procedure.

The status vocabulary includes `TARGET_CANDIDATE`, `TARGET_CONFIRMED_FOR_READ_ONLY_INSPECTION`, `IDENTITY_INSUFFICIENT`, `TARGET_MISMATCH`, `MULTIPLE_CANDIDATES`, and `DEVICE_UNAVAILABLE`. Confirmation is scoped to this bounded read-only inspection and never enables writing.

## Read-only isolation evidence

The generated `physical-preflight-build.json` records:

- `contains_writer=false`
- `contains_block_registry=false`
- `contains_filesystem=false`
- `contains_partition_publisher=false`
- `physical_write_authorization=false`
- empty target identity pin for the tested inventory-only image
- `linked_symbol_audit.status=PASS`
- SHA-256 of the audited kernel link map

The link-map audit rejects 40 writer, flush, block-registry, storage-initialization, partition-publication, mount, and Phase 7D symbols. The audited map hash is `a2b4a65b3fa970105a70b716d8dfbb16daa59d7a7bce94cd2be42ed52dc79bd4`. The compile-time BOT allowlist for the physical preflight profile admits only inquiry/readiness/sense, capacity, VPD 0x80/0x83, and bounded READ(10)/READ(16) commands. Other commands are rejected before transport. Timeout/removal does not invoke BOT reset recovery in this profile.

No `WRITE(10)`, `WRITE(16)`, `SYNCHRONIZE CACHE`, `FORMAT UNIT`, `UNMAP`, `WRITE SAME`, or other media-mutating CDB is exposed by the profile. There is no physical-write authorization setting or automatic restoration path.

## Geometry and partition inspection

Geometry calculations are overflow-checked, and supported logical sector sizes are restricted to 512 and 4096 bytes. Reads are bounded to device capacity, use capped transfer sizes, and include LBA 0, last valid LBA, sequential and multi-sector samples, and unaligned buffer handling. Transport uncertainty stops the suite and is reported as failed or inconclusive rather than triggering destructive recovery or repeated reset/reinitialization.

The pure host-tested partition parser handles protective and primary MBR entries, GPT primary and backup headers, entry-array CRCs, header CRCs, disk GUID agreement, partition bounds, overlap, unsupported layouts, and bounded entry metadata. It does not publish partitions or repair metadata. NTFS is not mounted.

QEMU's attached fixtures are deliberately not parsed by the guest: the inventory image has no expected VPD 0x83 pin, and the small QEMU images do not match the Hitachi geometry. Parser outcomes come from the host suite and must not be described as QEMU guest partition inspection.

## QEMU validation

Command:

```powershell
.\tests\UsbStoragePhysicalPreflightQemu.ps1
```

The test creates fresh regular-file-backed images under the verification directory and supplies them to QEMU as read-only USB storage. It performs whole-image SHA-256 checks before and after each case and reads per-device QMP block statistics. The 12 completed boots were:

| Scenario | Result | Whole-image hashes | QMP writes / flushes | Target-specific reads |
|---|---|---|---|---|
| 512-byte sectors, MBR fixture | PASS | unchanged | 0 / 0 | NOT_TESTED |
| 4096-byte sectors, GPT fixture | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Invalid GPT metadata | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Overlapping MBR partitions | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Capacity mismatch | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Duplicate bridge serial | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Three-device inventory, boot-media stand-in included | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Two enumeration orders | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Device removal before target selection | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Read-error backend configured | PASS | unchanged | 0 / 0 | NOT_TESTED; injected read not triggered |
| Missing USB serial / unusable generic VPD 0x83 | PASS | unchanged | 0 / 0 | NOT_TESTED |
| Unsupported 520-byte sector geometry probe | PASS | unchanged | no media operation | Host parser and QEMU reject it |

The QEMU scenario report is `build/verification/usb-storage-physical-preflight-qemu/results.json`. Host parser checks additionally cover valid 512-byte MBR, valid GPT at 512/4096, invalid CRC, overlap, out-of-range entries, primary/backup metadata disagreement, unsupported sector size, malformed identifiers, duplicate identifiers, read callback failure, and out-of-range-read rejection.

Because the QEMU emulated device does not provide a usable unique LU designator and its capacity is intentionally not the Hitachi's, the QEMU matrix cannot verify the pinned READ CAPACITY/sector/partition read path. The configured QEMU read-error backend was not triggered for the same fail-closed reason.

## Build artifacts

The inventory-only build completed successfully and produced:

- ISO: `build/usb-storage-physical-preflight/seyrix-usb-physical-preflight.iso`
- Kernel: `build/usb-storage-physical-preflight/seyrix-kernel.elf`
- Link map: `build/usb-storage-physical-preflight/kernel.map`
- Marker: `build/usb-storage-physical-preflight/physical-preflight-build.json`

SHA-256 at report time:

| Artifact | SHA-256 |
|---|---|
| ISO | `9780f98dae0000bfbb9b7e100321ab84c84a67c0acd50701f7012392fc57e206` |
| Kernel ELF | `46c679340f0d7b9c590fa19514887c466b774216dc624776c9978b5f271e39fb` |
| Link map | `3ab962a4a34152f901ee10361bd1dd67543b292cc32e7bfd8eeb938f473efb08` |

Rebuilds may change image hashes; recalculate them for any execution artifact and verify that its marker and link-map hash correspond to that build.

## Regression results

| Regression | Status | Evidence / note |
|---|---|---|
| Phase 8B.5 host identity, geometry, MBR/GPT, CRC, overlap, range, and fail-closed checks | PASS | `UsbStoragePhysicalPreflightHost.ps1` |
| Phase 8B.5 read-only QEMU inventory | PASS | 12/12 boots; images unchanged; QMP writes/bytes/flushes all zero |
| USB descriptor, topology, BOT, storage, keyboard, and preflight command whitelist host checks | PASS | `UsbStoragePhysicalPreflightHost.ps1` and `UsbWriteHost.ps1` |
| Phase 8B.2 USB write QEMU suite | PASS | 11/11 cases on disposable regular-file-backed QEMU images; mutations bounded to declared scratch ranges |
| Phase 8B.3 reboot verification | PASS | 18/18 fresh Boot A/Boot B cases; Boot B reported zero writes and flushes |
| Phase 8B.4 fault injection | PASS | 8/8 deterministic scenarios, including DMA containment and Boot B verification |
| Phase 7C2 BIOS/UEFI USB storage matrix | PASS per case | 14/14 result files; wrapper stopped on incomplete Limine checkout in scratch, then the final raw UEFI case passed independently after scratch-only repair |
| USB read-only diagnostic QEMU | PASS | Disposable MBR/FAT32 image unchanged; zero writes/flushes; keyboard detected |
| USB keyboard, topology rejection, and controller-negative regressions | PASS | `UsbKeyboard.ps1`, `UsbTopologyRejected.ps1`, and 6/6 `UsbNegative.ps1` fault cases |
| General storage, FAT32, and partition preflight host suites | PASS | `StorageHost.ps1`, `Fat32Host.ps1`, `PartitionPreflightHost.ps1` |
| NVMe and AHCI host suites | PASS | `NvmeHost.ps1`, `AhciHost.ps1` |
| FAT32 QEMU and VFS regressions | PASS | Read-only NVMe/GPT/FAT32/VFS run; VFS passed at 64, 128, and 256 MiB with 20 cycles per size |
| Production smoke | PASS | `Smoke.ps1 -Production` reached the idle shell |
| Diff whitespace check | PASS | `git diff --check` |

Tests ran in an isolated copy so the original ignored `build/verification` diagnostics and the untracked `artifacts/phase8a-usb-storage-readonly/` directory were not overwritten. The configured Clang path was unusable in this environment; test-process-only overrides selected Unity Clang and the configured LLD. No repository build configuration was changed for that workaround. The Phase 7C2 wrapper issue was limited to the scratch copy's incomplete Limine checkout; the original checkout was left untouched.

## Limitations and remaining blockers

1. No real Hitachi USB VID/PID, SCSI INQUIRY fields, or usable VPD 0x83 LU identifier have been recorded in the prior engineering reports. Inventory must be collected and correlated before a pinned image can be built.
2. A bridge may synthesize or duplicate its SCSI/VPD identity. If Windows-side model/physical serial evidence cannot distinguish the underlying HDD from another disk behind that bridge, stop with `IDENTITY_INSUFFICIENT`.
3. LUN 0 is the only supported logical unit in this diagnostic.
4. QEMU verified inventory-only behavior and image immutability, not target-specific media reads or physical hardware.
5. Software regression coverage is complete. Physical target reads remain unverified because no independently reviewed unique device identity pin is available; the QEMU identity was intentionally insufficient and stayed fail-closed.
6. The procedure requires a separate manual identity/build review before any read-only physical execution. A read-only `PASS` does not authorize physical writing or Phase 8B.6.

## Physical status and instructions

Codex Cloud did not execute physical hardware tests. No physical storage was written or flushed; no physical USB passthrough or raw host disk was used. The procedure is in [phase8b5-physical-usb-preflight-procedure.md](phase8b5-physical-usb-preflight-procedure.md). It specifies inventory-only collection, Windows-side correlation, separate review for a pinned build, artifact hashes, serial/framebuffer capture, stop conditions, and engineering evidence submission.

The branch is **not ready for a separately reviewed read-only physical test yet** because the target's independent identity attributes have not been observed. Software verification does not substitute for that identity review. This Phase 8B.5 branch contains no physical-write authorization and was not merged into `main`.
