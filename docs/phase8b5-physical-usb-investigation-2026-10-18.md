# Phase 8B.5 Physical USB Boot Investigation

Date: 2026-10-18

## Finding

The reported physical run does not identify which USB device produced `USB: device rejected; shell continues.` The old message was emitted whenever `enumerate_device()` returned false, and did not include a device identity or the failure point. The presence of the powered Hitachi drive during boot is not enough to attribute that message to its USB-to-SATA adapter.

`TARGET_CANDIDATE` is a preliminary geometry and INQUIRY filter, not proof that the candidate is the Hitachi disk. The unpinned preflight ends `INCONCLUSIVE` and leaves the partition and media-read checks `NOT_TESTED`. No target-specific reads are enabled by that result.

The driver supports USB Mass Storage Bulk-Only Transport (BOT), interface class/subclass/protocol `08/06/50`. It does not implement UASP (`08/06/62`). UASP-only storage is now identified and rejected before BOT or SCSI commands are sent. The physical adapter's actual interface protocol was not captured in the reported run, so whether that adapter exposes BOT or UASP remains unknown.

## What the code accepts

`usb_storage_configuration()` selects an alternate-setting-zero interface only when it is class `08`, subclass `06`, protocol `50`, with one bulk IN and one bulk OUT endpoint that pass descriptor validation. Protocol `62` does not match BOT and does not enter the BOT/SCSI transport. If the device has no other supported interface, enumeration rejects it. If the configuration includes another supported interface, such as HID, that interface can still be handled without submitting storage commands for UASP.

`usb_scsi_discover()` probes INQUIRY, TEST UNIT READY, READ CAPACITY(10), and, when required, READ CAPACITY(16). The physical-preflight build records the failed command stage and distinguishes a USB transport/protocol failure from a SCSI command rejection, a device-not-ready result, and a malformed SCSI response. It retains a failed storage device in the inventory so it can report the failure rather than losing the device behind a generic enumeration rejection.

VPD page `0x83` is optional for candidate classification. The VPD parser separately reports an absent page, malformed page, no usable logical-unit designator, ambiguous designators, a valid designator, or an undersized output buffer. VPD query transport failures and SCSI errors are logged separately, including the page and sense data when available.

## Meaning of `TARGET_CANDIDATE`

The candidate predicate requires all of the following:

- A mass-storage device selected through BOT, with valid geometry and valid SCSI INQUIRY.
- Exact capacity of 160,041,885,696 bytes: 312,581,808 logical blocks of 512 bytes each.
- Printable INQUIRY vendor, product, and revision fields.

The predicate does not require a VPD `0x83` identifier, USB VID/PID, USB serial, or evidence that the bridge-reported INQUIRY strings describe the physical disk. With no selected index and no operator confirmation, exactly one matching device is classified `TARGET_CANDIDATE`; multiple matches are `MULTIPLE_CANDIDATES`. Neither status authorizes target-specific reads.

The existing confirmation path still requires a unique candidate matching the configured VPD `0x83` logical-unit identifier, USB VID/PID, SCSI INQUIRY vendor/product/revision fingerprint, and exact geometry. The code revalidates identity before reads. USB serial remains corroborative only. Without that reviewed identity pin, geometry, partition, and target-specific read tests stay `NOT_TESTED` and the final result stays `INCONCLUSIVE`.

## Diagnostic changes

On enumeration rejection, diagnostics now include:

- Enumeration stage and a specific reason string.
- Root port, xHCI slot, and USB route.
- VID/PID and USB device class tuple when the device descriptor was validated; otherwise an explicit unavailable marker.
- Interface number, alternate setting, and separate class, subclass, and protocol fields when an interface descriptor was parsed; otherwise an explicit unavailable marker.
- The packed class tuple as a compact compatibility field.

Storage discovery failures include the SCSI stage, failure category, BOT/SCSI result, and sense key/ASC/ASCQ. VPD query failures identify transport failure, SCSI rejection, or invalid response independently of the VPD identifier status. These diagnostics make the old generic shell message attributable when the relevant descriptors could be read, while clearly marking identity fields unavailable when enumeration failed earlier.

The UASP-only diagnostic says that BOT protocol `0x50` is required and that no storage transport was submitted. No identity guards, read authorization rules, or fail-closed behavior were relaxed.

## Regression results

- The host regression passed identity, geometry, MBR/GPT CRC, overlap, range, malformed-identifier, selection, BOT/SCSI readiness and capacity, prohibited-opcode, timeout/disconnect, xHCI storage lifecycle, USB topology, and HID mouse checks.
- `UsbStoragePhysicalPreflightQemu.ps1` passed its 13-boot inventory matrix, including multiple disks, reordered enumeration, removal, read-error configuration, missing/unusable VPD, and UASP-only `08/06/62`.
- In every QEMU inventory case, QMP recorded zero USB backing-device writes and flushes, and each disposable media fixture retained its original whole-image hash. The UASP case also recorded zero reads and no BOT/SCSI discovery.
- The preflight kernel and ISO rebuilt successfully. `git diff --check` passed; Git reported only line-ending conversion warnings for existing PowerShell/C# working-tree files.
- A production USB-storage QEMU regression with UEFI, multiple disks, and hotplug had also passed during this investigation, before the final additive rejection-log fields.

QEMU validates the driver path and the UASP rejection behavior, but cannot establish which protocol the physical adapter exposes or how that adapter behaves with this xHCI controller.

## Physical follow-up

Another physical run is necessary to identify the previously rejected device and determine whether the Hitachi adapter exposes BOT, UASP, or a different unsupported interface. Use the rebuilt, unpinned inventory-only preflight and capture the complete serial output. Match each `USB_ENUM_REJECT_*` record to its VID/PID and interface tuple, then inspect any `USB_PREFLIGHT_SCSI_DISCOVERY_*` or `USB_PREFLIGHT_VPD_QUERY_*` record for the failure stage.

That run may issue only the existing read-only discovery commands (INQUIRY, TEST UNIT READY, REQUEST SENSE as needed, READ CAPACITY, and VPD inquiries). It must keep `USB_PREFLIGHT_TARGET_AUTHORIZATION=NO_IDENTITY_PIN`; the existing behavior then issues no target-specific block reads. Do not use a pinned image until the VPD/USB/SCSI identity tuple has been independently reviewed and approved. No partition or filesystem operation is needed for this diagnosis.
