# Seyrix Phase 8B.5 engineering report

Date: 2026-10-20. Repository evidence: branch
`phase8b5-physical-usb-preflight`. Phase 8B.5 is the most recently completed
phase evidenced by this checkout. Phase 8H material is explicitly marked
pending or blocked before its planned security scan began.

## Current development status

Phase 8B.5 provides an isolated USB mass-storage inventory and read-only
preflight profile. Software acceptance for inventory-only behavior and the
documented regression campaign is recorded as passing. Physical target-specific
inspection is not accepted: QEMU did not provide a unique LU designator for the
intended disk, and no independently reviewed physical identity pin is recorded.
No physical execution, media write, or flush was performed. Phase 8H remains
pending.

## Completed work

- Added an inventory-only UEFI build profile with a positive source allowlist.
- Added bounded USB BOT inquiry, readiness, capacity, VPD, and read operations;
  target-specific reads require a unique, revalidated identity pin.
- Kept the profile outside the generic block registry, partition publication,
  filesystems, writable storage, and physical-write authorization paths.
- Added host identity/geometry/partition checks and a disposable-image QEMU
  inventory matrix.
- Follow-up commits through October 19 condensed USB enumeration diagnostics
  and recorded inventory-only image verification.

## Implementation summary

The dedicated build is selected with
`Build.ps1 -UsbStoragePhysicalPreflight -BootCheckpoint 0`. The profile uses
xHCI and USB BOT but does not register block devices or initialize a filesystem.
Inventory-only builds have an empty identity pin. A pinned build requires the
USB VID/PID, exact SCSI INQUIRY fields, an observed unique VPD 0x83 LU identifier,
and expected geometry; missing, duplicated, or changed identity fails closed.
The compiled BOT command allowlist excludes media-mutating commands. Geometry
and reads are bounded and overflow-checked; uncertain transport outcomes stop
inspection. The associated physical procedure is retained at
[phase8b5-physical-usb-preflight-procedure.md](phase8b5-physical-usb-preflight-procedure.md).

## Test results and verification evidence

The historical acceptance and preflight reports record the following results:

- Host identity, geometry, MBR/GPT, CRC, overlap, bounds, and fail-closed tests:
  PASS.
- Historical inventory-only QEMU matrix: 12 boots PASS, with unchanged
  whole-image hashes and zero QMP write operations, write bytes, or flushes.
- USB write experiment 8B.2: 11/11 cases; reboot verifier 8B.3: 18/18 cases;
  fault-hardening 8B.4: 8/8 cases.
- Storage, USB, FAT32, partition preflight, NVMe/AHCI, VFS, and production smoke
  checks were recorded passing. The Phase 7C.2 wrapper had an incomplete Limine
  checkout in the isolated copy; 14 per-case result files passed after the
  missing checkout files were restored in that temporary copy.
- The inventory image's audited link-map marker reported `PASS`; the report
  records `contains_writer=false`, `contains_block_registry=false`,
  `contains_filesystem=false`, `contains_partition_publisher=false`, and
  `physical_write_authorization=false`.

Cleanup verification on 2026-10-20 reran the Phase 8B.5 host suite and the
QEMU inventory suite. The host suite passed the identity, geometry, partition,
xHCI, BOT, and read-only whitelist checks. The rebuilt inventory image passed
13 QEMU boots; each disposable backing image remained unchanged and QMP reported
zero writes and flushes. The suite also rejected an unsupported UASP interface
with one concise warning and zero storage operations. These checks do not verify
physical hardware or target-specific reads.

## Known bugs and limitations

- QEMU did not expose a usable unique VPD 0x83 identifier, so target-specific
  geometry, sector, and partition reads were not tested in the guest.
- The intended physical device's USB VID/PID, SCSI INQUIRY fingerprint, and
  independently corroborated LU identifier are not documented. Bridge identity
  may be synthetic or duplicated.
- Only LUN 0 and bounded supported sector sizes (512 or 4096 bytes) are handled
  by this preflight path. NTFS is not mounted.
- The QEMU suite validates inventory-only behavior and image immutability; it is
  not physical hardware acceptance.
- Phase 8H security scanning remains pending; its existing baseline results do
  not constitute a completed security audit.

## Hardware compatibility status

Earlier project-owner evidence records physical Phase 6A USB keyboard acceptance.
The inventory-only Phase 8B.5 image has documented QEMU verification, but no
physical USB storage passthrough, target identity confirmation, or physical
media inspection is evidenced here. Additional motherboard, firmware, and USB
hub combinations remain unverified as described in
[hardware-compatibility.md](hardware-compatibility.md).

## Outstanding risks

- A bridge can synthesize or duplicate USB/SCSI identifiers; a plausible string
  alone cannot safely identify the underlying disk.
- The intended target must be correlated with independent Windows-side device
  evidence before a pinned image is prepared. Any ambiguity must stop inspection.
- Inventory-only QEMU results do not establish physical controller behavior,
  identity, or target-specific read reliability.
- Do not treat the read-only preflight as authorization for writes or as
  acceptance of a writable filesystem.

## Rolling development image tooling (2026-10-20)

Added `scripts/Build-Seyrix.ps1` as a small entry point over the existing
`Build.ps1`, `New-Image.ps1`, and `New-UsbImage.ps1` workflows. The canonical
outputs are `build/seyrix.iso` (BIOS/UEFI El Torito) and
`build/seyrix-dev.img` (128 MiB GPT with one FAT32 EFI System Partition).
`build/seyrix-usb.img` remains separate for compatibility. ISO replacement now
uses a staged file and validates its El Torito catalog before publication. The
dev image is fully regenerated into a temporary file, checked by the existing
on-image reader, then atomically replaced. A sidecar hash manifest prevents
replacement if the published image was edited; failed publication retains
transaction evidence or rolls the prior image back.

Incremental file updates and persistent user/application storage are not
supported: the existing layout has only the EFI System Partition. Each regular
dev-image update rebuilds that image, and any altered bytes block replacement
until reviewed. No new disk format was introduced. No physical disk operation
is used.

### Rolling build verification follow-up (2026-10-20)

Reviewed baseline commit `88530f9` (`build: implement rolling development
images`). The insufficient-memory error came from the PowerShell inspector,
before QEMU started: PowerShell variable names are case-insensitive, so the
typed string parameter `$Image` collided with the `$image` byte-array local.
Assigning 128 MiB of image bytes to that variable coerced the array into one
large string and exhausted memory. The on-image validator itself passed when
given a byte array. The inspector now uses `$ImagePath` for the path parameter
and `$imageBytes` for the buffer.

`Build-Seyrix.ps1 -Verify` rebuilt the regression profile and passed both the
BIOS smoke boot and a raw USB-disk boot through QEMU 11.0.50, EDK2 UEFI and
QEMU xHCI. The boot used a fresh variables image, `format=raw,snapshot=on`, and
no CD-ROM. Image validation and its in-memory corruption controls passed; the
regression kernel reached the idle loop with interrupts enabled. Afterward,
`UsbBoot.ps1` also booted the ordinary production dev image to its shell with
interrupts enabled. UEFI framebuffer output was not asserted because the
captured UEFI serial stream omitted the final framebuffer marker; BIOS and
UEFI results are QEMU results, not physical hardware acceptance.

Repeated ISO hashes differed even though all seven files had the same names,
sizes, and contents and the file listing order was stable. The first byte diff
was in the ISO system area/GPT metadata; fixing only PVD and file dates still
left varying GPT identifiers and their checksums. `New-Image.ps1` now assigns
a stable, distinct GPT disk GUID per ISO profile and sets the PVD and all file
timestamps to 2000-01-01. Two complete `Build-Seyrix.ps1 -UpdateImage` runs then
produced identical outputs: ISO SHA-256
`6ff2d232ef475b61ced0907dbb8395490b85acfff0ce1ef53673cf97f18f0e9b`, and dev
image SHA-256
`df27c3f89a32ae02b2e82d3a44af53498da35b71fe72c0299a281fa825a9939e`. Both ISO
builds validated BIOS and UEFI El Torito entries. The listing, timestamps,
extents, GPT identifiers, and PVD metadata were stable; every file was dated
Jan 1, 2000.

`tests/UsbStoragePhysicalPreflightQemu.ps1` passed the Phase 8B.5 host checks
and all 13 QEMU inventory boots. Disposable backing-image hashes remained
unchanged and QMP reported zero writes and flushes; no target-specific reads
were attempted without a unique identity. A final standalone USB image
inspection with negative controls also passed after removing an unnecessary
forced-GC call. No physical storage was accessed. Persistent-data preservation
and injected publication-failure rollback were not re-exercised in this
follow-up; their existing implementation and guarantees were left unchanged.

## Recommended next development steps

1. Collect inventory-only evidence on the intended hardware using the retained
   procedure, without target-specific reads.
2. Correlate USB/SCSI attributes with independent Windows-side physical-device
   evidence; stop if identity is ambiguous or duplicated.
3. Review the exact pin, source revision, build marker, link-map audit, image
   hash, and bounded read procedure before any separately approved physical
   read-only inspection.
4. Complete Phase 8H's blocked security audit only after its execution
   prerequisites are available.
5. Keep physical writes and production writable mounts out of scope until their
   separate safety and acceptance criteria are met.
