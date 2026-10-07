# Phase 7C.2 — read-only USB Mass Storage

Implementation date: 2026-10-07. Native acceptance, all fourteen USB storage
QEMU cases and prior storage/USB regressions pass. Physical USB storage
validation requires real hardware and is pending.

## Production path

USB interface → existing xHCI → Bulk-Only Transport → SCSI transparent
commands → generic `block_read` → unchanged GPT → unchanged VFS/FAT32.
The new command/descriptor model is `kernel/drivers/usb/usb_storage.c`;
the hardware adapter remains beside the existing enumeration and retirement
code in `xhci_device.c`. No filesystem implementation or filesystem ABI was
changed. USB storage is enabled in ordinary builds alongside NVMe and AHCI.

Supported alternate-zero interfaces have class `08`, subclass `06`, protocol
`50`, exactly one Bulk IN and one Bulk OUT endpoint. The common USB validator
checks descriptor lengths, total length, interface/alternate uniqueness,
interface counts, endpoint addresses, duplication and endpoint counts before
BOT selection. BOT validation checks endpoint attributes and packet sizes.
Full-speed, high-speed and direct SuperSpeed root attachments are supported.
SuperSpeed bulk endpoints require immediately associated six-byte companions,
no streams, valid Max Burst and zero reserved fields. SuperSpeed EP0 uses the
descriptor exponent for its 512-byte packet size. Low-speed bulk is rejected.

Existing USB2 hubs and bounded route/TT ancestry remain in use. Unsupported
class/subclass/protocol combinations, including UAS `62`, never become block
devices. Existing supported keyboard interfaces take priority within a
device's configurations; simultaneous HID and BOT functions on one composite USB device
are not claimed by this phase. Separate keyboard and storage devices coexist.
SuperSpeed hubs and SuperSpeed HID remain unsupported.

Supported direct-access SCSI disks publish `usb0`, `usb1`, etc. Names increase
on successful publication and are not reused after removal in the same boot.
They are discovery names, not persistent media identities. GPT children use
ordinary names such as `usb0p1`. A device without GPT remains a readable root
block device. Invalid GPT never publishes partially validated children.

## BOT and SCSI validation

Every command has a 31-byte CBW, an optional IN data stage and a 13-byte CSW.
The CBW builder owns the signature, monotonically increasing nonzero tag,
LUN zero, direction, transfer length, command length and zero padding. A
whitelist admits only TEST UNIT READY, INQUIRY, REQUEST SENSE, READ CAPACITY(10),
READ CAPACITY(16), READ(10) and READ(16). No write, cache synchronization,
format, unmap or ATA passthrough command is implemented. Generic writable
and flushable capabilities remain false.

CSW validation checks exact size, signature, matching tag, bounded residue,
status and exact data completion. A passed command with missing data or
nonzero residue is a transport error. A failed command remains a SCSI failure;
its residue may describe unprocessed bytes even when USB transported them.
Phase errors, invalid status/signature/tag and inconsistent passed-command
residue invoke reset recovery. Transport failure is never successful SCSI
completion. Tag exhaustion fails closed before hardware submission.

Data-stage stalls clear the IN halt before obtaining status. A stalled CSW
gets one clear-halt/retry. BOT reset recovery follows class reset, Clear Feature
HALT on IN, then Clear Feature HALT on OUT. The adapter also resets/stops the
xHCI endpoint and updates its dequeue pointer before reuse. Recovery never
issues a media write. The normative recovery order is specified by
[USB-IF Bulk-Only Transport 1.0, section 5.3.4](https://www.usb.org/sites/default/files/usbmassbulk_10.pdf).

SCSI fields use big-endian encodings; BOT wrapper fields use little endian.
INQUIRY rejects disconnected logical units, unsupported peripheral types and
truncated standard identification. The removable bit is retained. Failed
commands request and parse sense key, ASC and ASCQ, including fixed and
descriptor sense formats. Medium absent fails discovery promptly. Unit
attention and becoming-ready conditions retry at most twenty times, with
500 ms between attempts. No command starts or modifies the medium.

READ CAPACITY(10)'s `ffffffff` sentinel selects READ CAPACITY(16). Geometry
checks reject last-LBA increment overflow, total byte-size overflow and logical
blocks other than 512 or 4096 bytes. READ(10) is used only when the complete
range and count fit its fields; other valid requests use READ(16). Runtime
unit attention or medium absence takes an already published device offline,
preventing a mounted device from silently adopting replacement media.

## Read and resource ownership

All hardware transfers use the device's owned, page-aligned DMA buffer.
Caller pointers, including unaligned generic kernel buffers, are copied
through a 4096-byte software bounce buffer. One CBW data stage is limited to
4096 bytes: up to eight 512-byte blocks or one 4096-byte block. Larger valid
reads split into multiple production READ commands. Byte counts, zero counts,
range subtraction and command addressing are checked before DMA. There is no
partial-success result; callers must discard their buffer after any failure.

The six-page per-device pool is unchanged. Storage repurposes the HID report
page as its Bulk OUT ring and uses the existing interrupt ring page for Bulk
IN. It has no HID report TD. The controller remains at the existing 52-page
resident DMA baseline in QEMU. No additional IRQ vector or storage worker is
allocated. Existing xHCI interrupt delivery and keyboard report rearming are
unchanged. Bulk completion events match slot, endpoint and TRB ownership before
satisfying the shared synchronous request.

Storage reads exclude controller topology work for the entire command/read,
including recovery. Topology discovery owns the same controller exclusively;
its own GPT reads may run while other callers receive `BLOCK_BUSY`. Keyboard
interrupt/report activity continues independently. An in-flight storage read
is never torn down by the topology worker. Native tests inject a real
production HID report event while a production storage read owns the controller.

Transfers use the existing bounded xHCI completion wait (two-second tick
deadline plus an iteration ceiling). Bulk waits are synchronous with interrupts
enabled; they do not introduce a new sleeping completion mechanism. A timed-out
request marks the controller failed: no ring reuse, later DMA or reset attempt
is allowed. Unknown hardware ownership keeps the controller/device/context/DMA
and associated registry objects quarantined for the remainder of the boot.
This can disable other devices on that controller; it is the existing xHCI
fail-closed policy rather than a claim of complete controller recovery.

## Disconnect and mounts

Port events invalidate the device producer. Root-port connection checks and
hub ancestry/change suppression also guard each bulk stage. The topology
worker retires a disconnected device only after storage ownership is released.
Successful Disable Slot completion establishes that its DMA can be reused.

For an unreferenced block tree, removal unregisters GPT children before the
root, then resets the device object into the existing DMA pool. If any root
or child is retained by a mount/open handle, the entire tree and stable driver
context remain offline; `storage` labels the root `OFFLINE (retained)` and
hardware reads fail. The slot can be retired, but the context is not recycled.
After unmount/release, the topology worker removes the tree. Mounted descendants
also keep their USB hub ancestor objects from being recycled. An uncertain
Disable Slot completion quarantines resources instead of freeing them.

The driver does not forcibly unmount filesystems or invalidate VFS's already
cached read-only metadata/data. Cached bytes may remain readable while mounted;
new media reads fail. Users should `umount` after unplugging a mounted disk.
Replug creates a new registry identity after the old retained tree is released.
NVMe and SATA runtime hotplug semantics are unchanged.

Only LUN 0 is supported. GET MAX LUN and multiple LUNs are deliberately omitted:
the existing USB object owns one serialized BOT interface and one stable block
tree. Multiple independent USB devices are supported within the existing
eight-device/controller and two-controller limits; hubs and retained offline
devices consume that same bounded pool.

## Verification and reproduction

Run `tests/Phase7C2.ps1` for prior Phase7A/7B/7C.1 and USB/xHCI regressions,
native tests, the USB matrix, image inspection and the physical artifact.
`-SkipPriorRegressions` skips only the older suites.

`tests/UsbTopology.ps1` builds native tests against the production descriptor,
BOT/SCSI model, generic block/GPT code and actual xHCI adapter/retirement code.
Hardware boundary doubles exercise malformed descriptors/endpoints, unsupported
protocols, CBW direction/tag/length, forbidden opcodes, malformed/wrong-tag CSW,
residue and phase errors, command failure, sense parsing, absent/not-ready
media, readiness retry bounds, capacities and 512/4096 geometry, READ10/READ16,
overflow, short data, stall/recovery, timeout/disconnect, serialization,
unaligned/split/partition reads, simultaneous keyboard input, retained roots
and children, partial initialization and disable-timeout quarantine.

`tests/UsbStorageQemu.ps1` uses disposable GPT/FAT32 fixtures and a USB keyboard
with PS/2 disabled. The matrix covers BIOS and UEFI, USB2 through the existing
hub stack, direct high-speed and SuperSpeed storage, 512/4096 logical blocks, multiple USB
disks, mixed NVMe/SATA/USB and mounted disconnect/unmount/replug. The shell proves:

```text
storage
storage readtest
mount usb0p1 /
ls /
cat /hello.txt
stat /hello.txt
checksum /tests/large.bin
/initramfs/bin/fatfiletest
umount
```

The shared `storage readtest` checks every root, including USB, with the same
read validation as NVMe and SATA. It now retains the root throughout validation
to keep unplug/replug from recycling a context between reads:
LBA zero twice, byte equality, an unaligned multi-block read, the last LBA,
FNV-1a checksums and `BLOCK_OK`. The filesystem program checks native file
descriptors, offsets, EOF, usercopy and read-only rejection. QEMU block counters
must show zero writes over the entire boot/session; fixture hashes must remain
identical. PMM baseline/final, resident DMA, handles, process slots, USB errors,
unexpected events and keyboard counts are asserted.

Evidence is in `build/verification/phase7c2/`, including serial logs, QEMU logs,
block counters, per-case results and the aggregate `results.json`.
Prior regression logs are `build/phase7c2-storage-regressions.log`,
`build/phase7c2-ahci-regressions.log` and
`build/phase7c2-usb-regressions.log`.
The final three AHCI raw-USB rehearsals were replayed after updating the
inventory expectation for the newly visible USB boot disk; their serial and
read-only proof files are in `build/verification/phase7c1/`. The final USB
storage run is recorded in `build/phase7c2-validation.log`.
Six existing controller-fault regressions (BAR, reset, CNR, capability,
command error and completion timeout) pass with MSI-X in
`build/phase7c2-usb-negative-regressions.log`. After restoring the ordinary
build, `build/phase7c2-final-physical-replay.log` records the exact final image's
raw USB boot replay.

Measured acceptance:

| Coverage | Result |
| --- | --- |
| Production USB parsers, BOT/SCSI model and xHCI adapter/ownership doubles | PASS |
| Full-speed USB2 hub, BIOS/UEFI, 512/4096-byte blocks | 4 cases PASS |
| Two USB disks plus NVMe/SATA, mounted disconnect/unmount/replug, BIOS/UEFI | 2 cases PASS |
| Direct SuperSpeed, BIOS/UEFI, 512/4096-byte blocks | 4 cases PASS |
| Direct high-speed USB2, two disks with root-port hotplug, BIOS/UEFI | 2 cases PASS |
| Direct high-speed USB2, UEFI, 4096-byte blocks | 1 case PASS |
| Exact physical image booted as USB through xHCI, two fixtures plus NVMe/SATA/keyboard | 1 case PASS |
| Phase7A NVMe storage matrix and Phase7B filesystem/corruption/VFS lifecycle matrix | PASS |
| Phase7C.1 native tests, MSI/INTx runtime matrix and three raw UEFI rehearsals | PASS |
| Phase6B.4 native topology, 18 BIOS/UEFI keyboard cases and excessive-hub rejection | PASS |
| Six existing xHCI controller-fault cases, bounded failure and DMA accounting | PASS |
| Whole-boot disk write operations/bytes in every final USB storage case | 0 |
| Physical USB storage hardware run | PENDING |

## Physical artifact and hardware procedure

The normal image is
`build/verification/phase7c2/physical/seyrix-ordinary-usb-storage-uefi.img`:
128 MiB, protective MBR, primary/backup GPT, FAT32 ESP and the ordinary x64 UEFI
removable-media loader. It includes NVMe, AHCI and USB storage, with boot
checkpoint zero and no diagnostic/regression mode. `SHA256SUMS.txt` and
`artifacts.json` record the exact image, kernel, map, initramfs and bootloader.
The final emulated case boots this image as a USB Mass Storage device through
xHCI with fresh UEFI NVRAM, alongside two disposable USB fixtures, NVMe, SATA
and a USB keyboard. No physical device is written by the build/test scripts.

Boot the image, insert an ordinary BOT flash drive, then run `storage` and
`storage readtest`. If its existing contents provide a valid GPT/FAT32 partition,
mount the name reported by `storage` and use the normal `ls`, `cat`, `stat` and
`checksum` commands, then `umount`. Names can differ because the boot USB disk
may itself register as `usb0`. Do not format or modify the inserted device.
Physical timing, firmware behavior, actual USB bridges, SuperSpeed bursts and
USB2 split transactions remain subject to hardware validation.
