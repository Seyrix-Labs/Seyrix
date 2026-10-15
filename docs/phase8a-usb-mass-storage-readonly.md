# Phase 8A — native USB mass storage, read-only

## Phase 8A.1 update (2026-10-15)

The complete Phase 7C.2 regression chain now passes, including all fourteen
USB storage QEMU cases. The `fatfiletest` capability expectation is corrected
without changing production capabilities. Bounded MBR entry, rejection,
publication and storage-enumeration diagnostics are included in the updated
read-only image. The physical `usb1p1` result remains unconfirmed because no
physical LBA 0 evidence was available. See
[`phase8a1-storage-stabilization-report.md`](phase8a1-storage-stabilization-report.md)
for the investigation, verification ledger, image hashes and exact physical
read-only evidence needed. Phase 8B remains design-only; see
[`phase8b-usb-storage-write-design.md`](phase8b-usb-storage-write-design.md).

Phase 8A enables native USB Mass Storage Class support over the existing xHCI
stack. USB storage devices are strictly read-only. This report supersedes any
earlier USB BOT writable/flushable capability descriptions; the Phase 7D
physical authorization path and its disarmed state are unchanged.

## Integration

The production path is USB configuration descriptors → BOT over xHCI bulk
endpoints → SCSI transparent commands → generic block layer → GPT or MBR
partition children → existing VFS/FAT32. The integration points are:

- `kernel/drivers/usb/usb_storage.c` validates class `08h`, subclass `06h`,
  protocol `50h` interfaces; builds BOT wrappers; validates SCSI responses;
  discovers LUN 0 and capacity; and constructs READ(10)/(16) commands.
- `kernel/drivers/usb/xhci_device.c` configures Bulk IN/OUT endpoint contexts,
  owns each transfer buffer and ring, adapts xHCI completion events to BOT,
  registers read-only block devices, and retires devices through the existing
  hub/topology lifecycle.
- `kernel/drivers/block.c` publishes partition children. A child inherits write
  or flush callbacks only when its parent has the corresponding capability.
- `kernel/drivers/gpt.c` remains the first partition parser. If no valid GPT is
  present, `kernel/drivers/mbr.c` parses and publishes MBR primary partitions.
- `kernel/drivers/storage.c` reports USB capacity, identity text, read-only
  callbacks and discovered partitions through the existing `storage` command.

USB storage supports the existing USB2 hub topology and direct USB2/SuperSpeed
root attachments. It requires exactly one Bulk IN and one Bulk OUT endpoint on
an alternate-zero interface. UAS (`protocol 62h`) and other protocols are not
submitted as BOT. Multiple USB disks coexist with USB keyboards; unsupported
composite layouts, SuperSpeed hubs, and multiple logical units are not claimed.
The build switch for this diagnostic is named `UsbStorageReadOnlyDiagnostic`;
the repository's existing `Phase8A` switch belongs to the SXFS filesystem work.

## Command and write boundaries

BOT emits a 31-byte CBW, an optional IN data phase, and a 13-byte CSW. It checks
wrapper signatures, exact CBW/CSW lengths, matching tags, status values,
residue bounds, and complete data for successful commands. Bulk stages have a
bounded xHCI completion wait. Stalls use endpoint clear-halt and BOT reset
recovery; invalid wrappers, phase errors, short successful reads, and failed
recovery do not return data as a successful block read. Timeouts quarantine
the controller and its DMA-owned buffers instead of reusing uncertain rings.

The only allowed SCSI commands are INQUIRY, TEST UNIT READY, REQUEST SENSE,
READ CAPACITY(10), READ CAPACITY(16), READ(10), and READ(16). The transport
builder rejects every other opcode before submitting a CBW. In particular,
WRITE, FORMAT UNIT, UNMAP, ATA pass-through, SYNCHRONIZE CACHE and other
write/flush commands have no transport path.

Read-only state is enforced independently at the SCSI whitelist, USB block
registration (read callback only), partition callback inheritance, and block
write/flush entry points. USB code does not acquire a physical-write grant.
The dedicated physical diagnostic build disables AHCI, NVMe and VirtIO block
initialization, so its `storage readtest` can address only USB storage. Normal
VFS mounts continue to use the explicitly named block device; errors do not
redirect reads to another disk.

## Geometry and partition limits

Supported logical block sizes are 512 and 4096 bytes. Capacity arithmetic,
LBA/count selection, request sizes and partition ranges use checked 64-bit
bounds. Reads are copied through a 4096-byte bounce buffer and split into
bounded READ commands. Unit attention, medium absence, disconnect and
transport failure return errors or take the USB block tree offline.

MBR support is read-only and limited to the four primary partition entries.
Extended/logical partitions and protective or hybrid GPT MBRs are rejected.
For 4096-byte logical blocks, MBR LBAs and counts are interpreted in 512-byte
units and must align to whole logical blocks. GPT remains preferred and its
protective MBR does not fall through to MBR publication. NTFS is not supported
by the current filesystem layer; the diagnostic image can inspect its block
geometry and read sectors, but cannot mount the Hitachi NTFS volume.

The inquiry vendor/product/revision strings are device/bridge-reported text.
They are not treated as proof of the underlying HDD identity. The diagnostic
does not hard-code the Windows JMicron description or bridge serial.

## Verification and physical limits

`tests/UsbTopology.ps1` builds and runs host checks for USB descriptors, BOT
CBW/CSW validation, SCSI sense/capacity, bounds, 512/4096-byte geometry,
malformed responses, timeout/disconnect/stall recovery, forbidden opcodes,
MBR parsing/publication and read-only block callbacks. The dedicated ISO QEMU
test boots the diagnostic profile with a disposable regular-file MBR/FAT32 USB
disk and USB keyboard; it checks MBR discovery, production block reads,
VFS/FAT32 reads, zero QEMU writes/flushes and unchanged backing-image hash. The
raw-image QEMU case separately boots the 128 MiB GPT/FAT32 image through x64
UEFI from an emulated USB device, enumerates a second sparse 160 GB MBR/FAT32
USB device and a USB keyboard, reads both block roots through their final LBAs,
checks each is reported read-only, and confirms zero QEMU writes/flushes plus
unchanged raw-image and target-fixture contents. The zero counters apply to the
two USB storage backends; EDK2 may update only its disposable per-run copy of
the UEFI variables file. The image reader validates
GPT CRCs, the single EFI System Partition, FAT32 metadata and byte-exact UEFI
loader/kernel/initramfs/config contents after writing the artifact. The
`tests/Phase6B4.ps1 -RuntimeOnly` suite also passed the BIOS/UEFI keyboard, hub-depth, hotplug,
dual-keyboard, dual-controller and rejected-topology cases. `tests/StorageHost.ps1`
passed generic block contracts, GPT and writable-backend propagation checks.

### Separate Phase 7C.2 `fatfiletest` capability investigation

The first Phase 7C.2 BIOS case stops at `fatfiletest` line 22, which expects
`unmount()` to return `BUSY` while the test has an open FAT32 file. The shell
has `PROCESS_CAP_ALL`, but `process_spawn` intentionally gives ordinary child
applications only the graphics capability. In a normal Phase 7C.2 build, the
Phase 8A immutable-initramfs fixture grant is not compiled. The mount syscall
therefore rejects the child with `ACCESS` before calling `vfs_unmount()`, so
the VFS open-file `BUSY` check is never reached. This is a test-context
expectation failure, not a USB or VFS regression. No permission check was
weakened; a future test correction should assert `ACCESS` from the unprivileged
child and exercise `BUSY` from a mount-authorized context.

### Initial physical read-only test (operator-reported)

The operator reports that Seyrix booted on real UEFI hardware and enumerated:

- USB0: 122,880,000 logical blocks × 512 bytes = 62,914,560,000 bytes
  (about 62.9 GB).
- USB1: 312,581,808 logical blocks × 512 bytes = 160,041,885,696 bytes
  (about 160.0 GB), matching the expected Hitachi capacity.

Both USB roots reportedly passed `storage readtest`; repeated LBA 0 reads were
identical, and multi-block and final-LBA reads succeeded. The operator reports
that no physical write or flush was intentionally performed. USB1's capacity
and bridge-reported inquiry text are not proof of the underlying HDD identity.
The physical screenshot did not establish successful publication of the
Hitachi's expected MBR partition, so that result remains unconfirmed.

At the time of this initial report, the full Phase 7C.2 storage regression
matrix had not completed. The 2026-10-15 Phase 8A.1 rerun completed the full
matrix, including BOT fault injection and fourteen USB storage QEMU cases; see
[`phase8a1-storage-stabilization-report.md`](phase8a1-storage-stabilization-report.md).

## Known limitations

- Physical MBR partition publication on the Hitachi remains unconfirmed.
- The Phase 7C.2 regression matrix is complete; physical MBR publication still
  needs the read-only serial evidence listed in the Phase 8A.1 report.
- USB storage writes and flushes are unsupported.
- UAS, extended/logical MBR partitions, and NTFS mounting are unsupported.

Host/QEMU verification uses disposable regular-file backing images only. This
commit-preparation session did not access raw physical disks or flash USB
media. The generated image paths and hashes are listed below; the raw image is
a local generated artifact rather than a Git object.

## Physical test procedure

Use only the already-prepared Seyrix diagnostic boot stick from the initial
test. This procedure does not authorize writing an image to physical media.

1. Shut down Windows. Connect only the prepared Seyrix boot stick and the
   Hitachi HDD through the JMicron USB-to-SATA adapter; disconnect unrelated
   USB storage.
2. Boot the test machine in x64 UEFI mode from the prepared stick. Secure Boot
   may prevent the unsigned Limine loader from starting. Do not change Windows
   boot configuration.
3. At the Seyrix shell, run `storage`. Confirm the expected USB roots and
   512-byte logical geometry. The initial test reported about 62.9 GB for
   USB0 and about 160 GB for USB1. Enumeration names and bridge inquiry text
   do not prove the underlying drive identity; stop if the hardware mapping
   or capacity is uncertain or an extra device appears.
4. Run `storage readtest` and require `READ TEST PASS` for each intended USB
   root. The command reads LBA 0 twice, a multi-block range, and the final LBA.
   It issues no writes or flushes.
5. Treat publication of the Hitachi MBR partition as unconfirmed unless the
   serial output explicitly shows its partition child. NTFS mounting is
   unsupported; do not mount or run format, partition, filesystem-write,
   cache-sync, or other mutating commands.
6. Record the read-only output, power the machine off, then disconnect the
   adapter and boot stick. Do not reconnect the Hitachi to Windows as part of
   this test.

Generated local artifact paths and hashes:

- Raw UEFI image: `artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly-uefi.img`
  (134,217,728 bytes; SHA-256
  `eae2801a10745b5311c422736ddf6285f9971c04bce87f5257806e0cd765d832`).
- ISO: `artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly.iso`
  (5,328,896 bytes; SHA-256
  `85612abfbf3b039a2dea0f7382abec86b591c74fd2bc8dfff864cda47ff2d3a3`).

Both contain the same verified diagnostic kernel and initramfs.

### Historical commit-preparation verification rerun

This records the earlier incomplete run. The `fatfiletest` expectation was
corrected in Phase 8A.1, and a later full `tests/Phase7C2.ps1` run passed.

- PASS: `tests/UsbTopology.ps1` host checks, including the SCSI read-only
  whitelist, BOT faults, MBR parser/publication, xHCI storage and USB keyboard.
- PASS: `tests/StorageHost.ps1` block contracts, GPT and writable-backend
  propagation.
- PASS: `tests/Phase6B4.ps1 -RuntimeOnly` USB keyboard, hubs, hotplug,
  multi-keyboard/controller and topology regressions.
- PASS: `scripts/New-UsbStorageReadOnlyDiagnosticImage.ps1` rebuilt and
  validated both images, then passed ISO and raw-UEFI QEMU runs. Both USB
  backends reported zero writes, zero write bytes and zero flushes; disposable
  backing images were unchanged.
- INCOMPLETE AT THAT TIME: `tests/Phase7C2.ps1 -SkipPriorRegressions` again stopped in its
  first BIOS case at `fatfiletest` line 22. The child lacks mount capability,
  so the syscall returns `ACCESS` before the test reaches the VFS `BUSY`
  condition it expects. The remaining Phase 7C.2 matrix was not run.

The generated local artifacts are
`artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly-uefi.img`
(134,217,728 bytes; SHA-256
`eae2801a10745b5311c422736ddf6285f9971c04bce87f5257806e0cd765d832`) and
`artifacts/phase8a-usb-storage-readonly/seyrix-usb-mass-storage-readonly.iso`
(5,328,896 bytes; SHA-256
`85612abfbf3b039a2dea0f7382abec86b591c74fd2bc8dfff864cda47ff2d3a3`). Both
contain the same verified diagnostic kernel and initramfs. The raw image
remains a generated local artifact rather than a Git object.
