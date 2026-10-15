# Phase 8A.1 — USB storage stabilization report

Date: 2026-10-15. Branch: `phase7d-physical-testing`, starting commit
`2dc4e464f2be2a348451bd05a8f40d9cf7d3965f`. This work keeps USB storage
read-only. No physical disk or USB media was accessed.

## Findings and changes

### Physical MBR discovery

USB storage discovery runs through these stages:

1. xHCI enumerates a supported Bulk-Only Transport interface, probes SCSI LUN
   0 and capacity, then registers a root block device with a read callback only.
2. `configure_storage()` scans GPT first. A valid GPT is published. GPT absence
   or invalid metadata triggers the MBR fallback. GPT I/O errors and scan-limit
   results stop discovery without reading MBR.
3. `mbr_scan()` reads LBA 0 through `block_read()`. It checks the 0xaa55
   signature, all four primary entries, boot/type fields, 512-byte start/count,
   device bounds, logical-block alignment and overlap. Protective GPT entries
   and extended/logical partitions are unsupported.
4. `mbr_publish()` registers `usbNp1` through `usbNp4`; a failed publication
   rolls back children created in that attempt.
5. `storage` enumerates each USB root and its registered children, then prints
   read/write/flush capabilities for every block device.

The former physical evidence proves that roots `usb0` and `usb1` were registered
and readable. Capacity maps `usb1` to the expected 160 GB device, but does not
show its LBA 0 contents or parser result. It cannot distinguish a missing MBR,
an unsupported or malformed entry, a publication failure, or a child that was
not displayed. No physical partition layout is inferred here.

The parser now emits a bounded record for the signature, each entry's boot
indicator/type/start/count, empty/accepted/rejected reason, scan result and
accepted count. Publication logs child name and range, or the failed entry,
reason and rollback. xHCI logs root registration/read-only state, logical
geometry, GPT result, whether MBR fallback ran, and its result. The QEMU
diagnostic test checks parser, publication and `storage` enumeration, including
`usb0p1` and the separate raw-UEFI boot-device/target mapping. Logs read only
LBA 0 already used by discovery; no additional physical reads are issued.

Required next physical evidence, collected only with the read-only diagnostic
image, is the serial section for the capacity-matched root:

- `USB block usbN: registered read-only`, its logical block bytes and count;
- `USB GPT usbN scan: ...`, including whether fallback was attempted;
- `MBR usbN signature [511:510]`, all four entry boot/type/start/count lines,
  and each entry's reason;
- `MBR usbN scan result`, accepted count, publication result/child range;
- the `storage` output showing the same root, its child list and read-only
  capabilities.

Keep the full capacity and USB topology listing with these lines to map `usbN`
to the intended device. If LBA 0 cannot be read, provide the logged read error
and BOT/xHCI failure context. Until this evidence exists, physical partition
discovery remains unconfirmed.

### Phase 7C.2 capability expectation

The mount syscall checks `PROCESS_CAP_MOUNT` before calling `vfs_unmount()`.
Ordinary child applications receive graphics capability only, so
`fatfiletest` gets `ACCESS`; it cannot reach the VFS open-handle `BUSY` check.
The test now expects `ACCESS`. The host VFS harness calls the kernel VFS entry
directly as an authorized context and asserts `BUSY` while a file is open.
Production capability assignment and syscall checks are unchanged.

### USB transport and read-only review

The requested host and QEMU suites exercise CBW/CSW structure, tags, residue,
status, malformed and short responses, bounded timeouts, DMA quarantine,
disconnect during reads, endpoint stalls/reset recovery, READ(10)/(16), range
arithmetic, partition bounds, multiple devices, keyboard coexistence and
read-only enforcement. They passed. No separate production transport defect
was reproduced, so no USB transport redesign or write path was added.

Read-only enforcement remains layered: SCSI opcode allowlist, USB root
registration, partition callback inheritance, generic block write/flush
capabilities and syscall/VFS behavior. The USB SCSI allowlist still excludes
WRITE, FORMAT, UNMAP, pass-through and SYNCHRONIZE CACHE. QEMU counters confirm
zero writes, write bytes and flushes for the USB backends.

## Verification results

Commands ran under PowerShell 7 (`pwsh.exe`). An initial invocation through
Windows PowerShell 5 failed because the repository script uses `$IsWindows`,
which that host does not define; the suites were rerun under PowerShell 7. The
first diagnostic assertion also expected GPT to be absent, but the fixture
correctly reports GPT invalid before MBR fallback. The assertion was corrected
to the observed format and both diagnostic QEMU runs passed.

| Verification | Result |
| --- | --- |
| `tests/UsbTopology.ps1` | PASS — descriptor, BOT/SCSI, fault, xHCI storage/mouse, MBR, bounds, disconnect, timeout/quarantine, reset, multi-device/keyboard and read-only whitelist regressions |
| `tests/Fat32Host.ps1` | PASS — production VFS/FAT32 host matrix; authorized VFS unmount returns BUSY with an open handle; unprivileged app expects ACCESS |
| `tests/StorageHost.ps1` | PASS — block contracts, capacity/exhaustion, bounded read signatures, scratch inspection, bounds, read-only and flush behavior |
| `tests/UsbStorageReadOnlyDiagnosticQemu.ps1 -Iso ...` | PASS — disposable regular-file MBR/FAT32 image, parser/publication/enumeration, keyboard, mounted read, zero USB writes/flushes |
| `tests/UsbStorageReadOnlyDiagnosticQemu.ps1 -RawUsbImage ...` | PASS — UEFI USB boot, separate sparse 160 GB target image, MBR target plus GPT boot device, keyboard, final-LBA reads, zero USB writes/flushes |
| `tests/Phase7C2.ps1` | PASS — prior regression chain plus all 14 USB storage QEMU cases; aggregate result records `priorRegressions: true`, `wholeBootDiskWrites: 0`, `status: PASS` |
| `git diff --check` | PASS |

All 14 Phase 7C.2 USB storage result files report PASS:

| Case | Result |
| --- | --- |
| `512-bios` | PASS |
| `512-bios-multi-mixed-hotplug` | PASS |
| `512-bios-multi-hotplug-hs` | PASS |
| `512-bios-ss` | PASS |
| `512-uefi` | PASS |
| `512-uefi-multi-mixed-hotplug` | PASS |
| `512-uefi-multi-hotplug-hs` | PASS |
| `512-uefi-multi-mixed-raw-usb` | PASS |
| `512-uefi-ss` | PASS |
| `4096-bios` | PASS |
| `4096-bios-ss` | PASS |
| `4096-uefi` | PASS |
| `4096-uefi-hs` | PASS |
| `4096-uefi-ss` | PASS |

The full Phase 7C.2 chain also passed Phase 7A NVMe host/QEMU and DMA tests;
Phase 7B FAT32 host, BIOS/UEFI shell, corruption and VFS lifetime tests;
Phase 7C.1 AHCI host lifecycle/write-ownership and BIOS/UEFI QEMU tests;
Phase 6B.4 keyboard/hub/topology regressions; and the USB topology suite.
Disposable regular-file images were the only writable test backends.

## Diagnostic images

The updated isolated diagnostic kernel prints the new discovery records. Both
artifacts are under ignored `build/verification`; the pre-existing untracked
`artifacts/phase8a-usb-storage-readonly/` directory was left untouched.

| Image | Bytes | SHA-256 |
| --- | ---: | --- |
| `build/verification/phase8a1-diagnostic/seyrix-usb-storage-readonly.iso` | 5,341,184 | `66de9f29ebc847f10ee6549824190a338c7862946c6275703f4666efb0a3a5c1` |
| `build/verification/phase8a1-diagnostic/seyrix-usb-storage-readonly-uefi.img` | 134,217,728 | `3dbd74cf3ea84bd065ea1fad477a84cd1daa5cba4396bb225ebc899dcdd94ab9` |

Both diagnostic boots and image inspections passed. The ISO QEMU case used a
disposable MBR/FAT32 file image; raw UEFI QEMU used a disposable sparse 160 GB
target and a separate boot image. No physical storage or host disk was read.

## Phase 8B recommendation

Keep ordinary USB storage read-only. The next milestone should be Phase 8B.1:
implement host-only BOT/SCSI WRITE and synchronization state-machine tests with
fault injection, without compiling a USB write submission path or exposing a
command. Then validate the isolated experimental path against disposable
regular-file QEMU devices. Physical testing needs a separate reviewed design,
explicit media authorization and acceptance gate.

The Phase 8B technical design is in
[`phase8b-usb-storage-write-design.md`](phase8b-usb-storage-write-design.md).
