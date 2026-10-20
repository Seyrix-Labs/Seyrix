# Seyrix Phase 8B.5 engineering report

Date: 2026-10-20. Repository evidence: branch `phase8b5-physical-usb-preflight`,
HEAD `885821f` (`fix(usb): condense enumeration rejection logs`). Phase 8B.5 is
the most recently completed phase evidenced by this checkout. Phase 8H material
is explicitly marked pending or blocked before its planned security scan began.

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

Verification run on 2026-10-20: `Build-Seyrix.ps1 -UpdateImage` successfully
built the kernel and userspace, produced and catalog-validated the BIOS/UEFI
ISO, and produced the validated dev image. Repeated updates produced no
phase-specific or timestamped copies; the dev-image bytes were reproducible
across repetitions. The ISO stayed at its canonical path but its SHA-256
changed across repeated builds; likely timestamp metadata was not isolated, so
byte-for-byte ISO reproducibility remains an outstanding limitation.
`tests/UsbStoragePhysicalPreflightHost.ps1` passed its
Phase 8B.5 USB/xHCI/BOT/read-only preflight host checks. The standalone
`Inspect-UsbImage.ps1 -Image ...` invocation could not allocate enough memory
while validating the 128 MiB image, although the image generator's in-process
validation passed. The existing BIOS Smoke regression boot passed in QEMU.
The UEFI QEMU boot was not reached because `UsbBoot.ps1` runs the failing host
image inspection first. Fault-injection preservation checks and partition/data
preservation checks were not run. No physical testing occurred.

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
