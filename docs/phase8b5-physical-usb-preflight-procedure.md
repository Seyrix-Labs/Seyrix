# Phase 8B.5 physical USB preflight procedure

**Purpose:** run the Phase 8B.5 read-only USB inventory and, only after a separate review, bounded read-only inspection of the Hitachi Deskstar HDS721616PLA380.

**Current state:** Codex Cloud has not tested physical hardware. No physical storage write, flush, filesystem mount, partition repair, or boot-media flashing is authorized by this phase. The target's observed SCSI INQUIRY fingerprint and VPD 0x83 LU identifier are not yet recorded in the engineering reports. The procedure must stop before target-specific reads until those values have been obtained and independently matched to the Hitachi by a reviewer.

## 1. Hardware and boot setup

Use:

- The Hitachi HDS721616PLA380 connected through the JMicron USB-to-SATA adapter, with its own power supply.
- A USB 3.x port on the intended xHCI controller. Record any hubs and their port path.
- A serial capture connection to the machine's UART, plus a camera or capture device for the framebuffer.
- The preflight ISO produced by the dedicated build below.

Prefer UEFI virtual optical media to boot the ISO. The ISO is configured for BIOS and UEFI optical boot. If the machine has no virtual optical media, stop until a separate reviewer approves a boot-media plan. Do not overwrite the Seyrix boot USB or any protected disk. Do not prepare boot media automatically, and do not use the experimental USB writer ISO.

Do not attach the Hitachi to Windows while Windows automount or filesystem activity may write to it. Compare against an existing Windows-side inventory captured under an approved read-only process. If no safe inventory exists, stop and obtain one under separate review; do not change Windows boot settings or disk attributes as part of this procedure.

## 2. Build inventory-only image

From the repository root in PowerShell 7:

```powershell
.\scripts\Build.ps1 -UsbStoragePhysicalPreflight -BootCheckpoint 0
```

The inventory-only image has no target pin. It lists USB mass-storage devices and their available descriptors and geometry, but it must report target geometry, partition inspection, and read tests as `NOT_TESTED`. It does not select a fallback device.

The exact output is:

```text
build/usb-storage-physical-preflight/seyrix-usb-physical-preflight.iso
```

There is no raw UEFI USB image in this profile. Verify the build marker says the expected identity pin is empty and the linked-symbol audit is `PASS`. Record SHA-256 values before moving the ISO:

```powershell
Get-FileHash .\build\usb-storage-physical-preflight\seyrix-usb-physical-preflight.iso -Algorithm SHA256
Get-FileHash .\build\usb-storage-physical-preflight\seyrix-kernel.elf -Algorithm SHA256
```

Transfer or mount only the ISO. Do not use `UsbStorageWriteExperimental`, `UsbStorageRebootVerifier`, or any raw-disk workflow.

## 3. Collect inventory and compare identity

Boot the inventory-only ISO with the Hitachi attached. Save the complete serial log and framebuffer image. The machine-readable serial fields include controller PCI identity, root port, hub route, USB VID/PID/revision, USB serial when available, SCSI INQUIRY strings, LUN, capacity, sector size, removable flag, and VPD page results.

Compare the inventory with a Windows-side record made under a read-only process. Useful Windows fields include the disk model, physical-disk serial, `UniqueId`, byte size, bus type, PnP device ID, and the adapter's USB VID/PID. Do not use a Windows disk number, drive letter, `usbN`, enumeration order, or USB bridge serial as authorization. In particular, the previously observed bridge serial `0123456789ABCDEF` is not a unique HDD identifier.

The expected byte capacity is `160041885696` (312,581,808 logical blocks at 512 bytes). Capacity is only a candidate filter. The current reports do not contain an observed USB VID/PID, SCSI INQUIRY fingerprint, or VPD 0x83 LU identifier for the physical Hitachi; do not fill these fields with guessed values.

Stop without rebuilding a pinned image if any of these apply:

- The capacity or sector size differs from the expected geometry.
- The Hitachi model cannot be correlated with the reported SCSI INQUIRY product and Windows-side physical disk record.
- VPD 0x83 does not provide one well-formed NAA, EUI, or 16-byte SCSI-name LU identifier.
- The identifier appears on another attached storage device, the inquiry strings are generic to the bridge, or the underlying HDD cannot be distinguished from another disk behind that bridge.
- The target is missing, not ready, or the topology changes while the inventory is being collected.

For any ambiguity, preserve the logs and report `IDENTITY_INSUFFICIENT`. Do not select the closest device.

## 4. Separate review and pinned build

Before any target-specific read, a reviewer must compare the inventory-only log against the Windows-side inventory and confirm that the VPD 0x83 identifier, USB VID/PID, and exact SCSI INQUIRY vendor/product/revision all describe the Hitachi. If a JMicron bridge reports a generic or repeated LU identifier and inquiry fingerprint, the review must reject the pin as `IDENTITY_INSUFFICIENT`.

Only after that review, rebuild with the exact observed values. USB VID and PID are the decimal values printed by the inventory image. Copy the inquiry fields exactly as printed; the build rejects quote and escape characters.

```powershell
.\scripts\Build.ps1 `
  -UsbStoragePhysicalPreflight `
  -BootCheckpoint 0 `
  -UsbPreflightVpd83Identifier 't3:REPLACE_WITH_OBSERVED_LOWERCASE_HEX' `
  -UsbPreflightUsbVid 'REPLACE_WITH_OBSERVED_DECIMAL_VID' `
  -UsbPreflightUsbPid 'REPLACE_WITH_OBSERVED_DECIMAL_PID' `
  -UsbPreflightInquiryVendor 'REPLACE_WITH_EXACT_OBSERVED_VALUE' `
  -UsbPreflightInquiryProduct 'REPLACE_WITH_EXACT_OBSERVED_VALUE' `
  -UsbPreflightInquiryRevision 'REPLACE_WITH_EXACT_OBSERVED_VALUE'
```

The placeholder `t3:` form above is illustrative only. Use the exact identifier emitted by the inventory image; accepted forms are well-formed `t2:`, `t3:`, or `t8:` identifiers. Do not infer an identifier from `0123456789ABCDEF`.

Review `physical-preflight-build.json` and confirm all five pin fields match the reviewed inventory. Verify the new ISO and kernel hashes with `Get-FileHash`. Preserve both the inventory-only and pinned artifacts and their hashes.

## 5. Execute and capture

Execution requires a second manual review of the pinned build marker, source allowlist, link-map audit, image hashes, hardware connections, and logs destination. The reviewer must confirm the intended ISO hash and the target identity fingerprint before boot.

Capture the full serial stream from reset through `USB_PREFLIGHT_FINAL_RESULT`, including any timeout or disconnect. Capture the framebuffer status. The concise framebuffer line is supplemental; serial output is the detailed evidence.

The pinned image rechecks the USB device descriptor, the complete storage configuration descriptor, serial string when present, SCSI INQUIRY, READ CAPACITY(10), VPD 0x80/0x83, geometry, and target pin immediately before its bounded read suite. It reports `TARGET_CONFIRMED_FOR_READ_ONLY_INSPECTION` only after the unique current-inventory match succeeds. This is not write authorization.

Stop and preserve evidence if the result is `DEVICE_UNAVAILABLE`, `TARGET_MISMATCH`, `MULTIPLE_CANDIDATES`, or `IDENTITY_INSUFFICIENT`; if revalidation fails; if a descriptor or capacity changes; or if a read fails or times out. Transport errors stop the preflight. The image does not BOT-reset or retry an uncertain transfer. Do not reboot-loop, reconnect repeatedly, mount the disk, or switch to another candidate as a recovery action.

## 6. Results to submit for engineering review

Submit:

- Reviewer identity and review time for the inventory-to-Windows match and the pinned build.
- The inventory-only and pinned ISO/kernel SHA-256 values and build markers.
- Complete serial logs and framebuffer captures from each boot.
- The Windows-side inventory record used for comparison, with disk numbers and drive letters excluded from the identity decision.
- USB topology and controller PCI identity, target status, VPD results, geometry results, partition status, read-test status, and final result.
- Any warnings, transport failures, disconnects, or differences between Windows and Seyrix observations.

Mark physical execution `NOT RUN` unless the pinned image was booted against the physical Hitachi and evidence was captured. QEMU results are not physical results. No write test or Phase 8B.6 action follows from a read-only `PASS`; both require new authorization and a separate review.
