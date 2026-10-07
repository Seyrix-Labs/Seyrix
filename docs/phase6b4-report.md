# Phase 6B.4 report

Status: Phase 6B.4 software acceptance passed on 2026-10-06. Production host
fixtures, all 18 BIOS/UEFI positive topology cases, third-hub rejection and the
Phase 0-6B.3 regression scopes passed. Physical coverage remains limited as below.

## Files created and modified

Created `tests/Phase6B4.ps1`, `tests/UsbTopology.ps1`,
`tests/UsbTopologyRejected.ps1`, `tests/usb_host.c`, `tests/usb_host.py`,
`tests/xhci_topology_host.c`, `docs/usb-hubs.md`, and this report.
Modified `kernel/drivers/usb/{xhci.c,xhci_device.c,xhci_internal.h,usb.c}`,
`kernel/include/seyrix/usb.h`, `kernel/arch/x86_64/pit.c`,
`tests/{UsbKeyboard.ps1,UsbNegative.ps1,Interactive.ps1}`, `README.md`, and
`docs/{usb.md,xhci.md,hid-keyboard.md,hardware-compatibility.md,architecture.md,verification.md}`.
Pre-existing Phase 6B.3 changes were preserved. No networking, audio, GUI, SMP,
USB storage or mouse implementation was introduced.

## xHCI portability and protocol model

CAPLENGTH, register bounds, slot/port/interrupter counts, context size, scratchpad
count and 4KiB page support retain bounded validation. HCCPARAMS1 AC64-clear
controllers accept below-4GiB frames and reject/return an out-of-range allocation.
HCSPARAMS2/3, HCCPARAMS1/2 and resource limits are logged. Controller stop/reset,
CNR and BIOS ownership remain bounded with conservative DMA quarantine. Context
updates retain only defined software fields; hardware-only state/address and opaque
words stay zero in input contexts. Strict production-enumeration fixtures verify
32/64-byte contexts and full-speed EP0 packet changes.

Supported Protocol records may be ordered arbitrarily, with multiple disjoint
USB2 and USB3 groups. Root records retain capability owner, revision, slot type,
physical number, connection/enable/reset state and speed mapping. Overlap/range/
PSI failures are rejected. Unknown capabilities are checked at their actual header
length. Standard USB2 rates may use arbitrary PSIV IDs, which remain separate from
USB speed categories. USB3 speed groups are identified without rejecting USB2
keyboard paths; SuperSpeed device enumeration remains deferred.

## Hubs, routes and TT

USB2 hubs require validated configuration/interface/interrupt endpoint and hub
descriptor. Power, status, all USB2 port-change clears and reset are implemented.
Configure Endpoint installs hub fields and interrupt IN. The ISR accepts a complete
bounded change bitmap, suppresses affected descendant keyboard reports and requests
deferred work. Rearming waits for change clearing. One independent worker also
scans topology every 250ms; power/reset waits sleep in worker context and leave
TTY processing independent. Hub-level status/change requests are supported.

Eight device objects per controller include hubs; eight ports per hub and two hub
tiers are supported. Route zero is a root device; nibble tiers append parent port
numbers (3 then 2 gives 0x23). The original root port is retained separately.
Excessive depth, holes, overflow and impossible paths/speeds are rejected.

Low/full-speed children inherit the nearest high-speed TT hub slot and the port
where high-speed signaling ends. A nested full-speed hub propagates that ancestry.
TT Think Time is copied to high-speed hub context. Multi-TT-capable hubs use
alternate-zero single-TT mode; optional multi-TT alternate selection is deferred.
The production context fields are tested with boundary doubles; physical split
transaction execution has not been validated in this session.

## Composite HID and lifecycle

Up to eight configurations are scanned in order. Every interface and endpoint is
validated; the first alternate-zero Boot Keyboard interrupt IN interface wins. A production
enumeration fixture also verifies fallback from a vendor-only first configuration
to configuration two, interface three, and the matching SET_PROTOCOL request.
A nonzero interface number, preceding vendor interfaces, extra endpoints and other
HID interfaces are supported by production-parser fixtures. Malformed configuration
bodies fail closed. SET_PROTOCOL selects Boot, SET_IDLE remains optional. The
existing eight-byte HID translator is unchanged, including modifiers, releases,
rollover rejection and held-key suppression. Each keyboard owns independent rings,
buffer and previous-key state; all producers use the existing shared character queue.

Root and hub-child connect/disconnect/replug use bounded deferred enumeration.
Disconnect disables producers before recursive retirement. Stop Endpoint cancels
each Running interrupt IN ring; forced stopped-transfer events are consumed before
Stop completion, followed by Disable Slot. A Stop racing an asynchronous endpoint
halt is accepted only after Context State Error and a non-running final context
are verified; other Stop failures quarantine the controller. Completed serialized
EP0 TDs are idle. DCBAA and
object metadata are cleared only after successful completion. If completion is
uncertain, the controller fails closed and the slot/object/DMA stay quarantined.
No stale report is accepted after observed detach. Fixed DMA storage is reused only
after confirmed retirement and is zeroed before a new attachment.

## Resource accounting

A successful controller reserves 52 DMA pages: four controller pages plus six pages
for each of eight reusable device objects. Scratchpads add at most 64 buffers and
one pointer-array page, remaining within the 128-page budget. Inactive pooled pages
are deliberately resident capacity, not leaked active objects. MMIO table pages,
PCI IRQ handles/table mappings and the single worker's guarded stack are measured.
The worker typically consumes 16 PMM pages; diagnostics report the measured value.
Runtime detach/replug changes active objects and slot ownership without changing
PMM consumption. Successful shell tests demand the same baseline/final PMM count,
zero process slots/handles/invariant failures and the expected four kernel threads.

## Test matrix and evidence

`tests/Phase6B4.ps1` runs Phase 0–6B.3 first, then the focused matrix. `-RuntimeOnly`
selects only focused tests. All USB QEMU tests remove i8042. The separate PS/2-with-xHCI
compatibility case retains PS/2 and requires exactly one additional USB worker. The full chain initially stopped on the legacy PS/2-with-xHCI assertion expecting
three threads instead of the now intentional four. Its PMM/process checks passed;
the corrected assertion and exact worker accounting were rerun successfully.
Completed earlier regression evidence was retained; the remaining Phase 6A,
6B.1, 6B.2 and 6B.3 scopes all passed in the continuation. The focused run passed
all 18 positive BIOS/UEFI cases. Its second-controller assertion was corrected to
sum IRQ/report counters while checking each controller's DMA pool. Third-hub
rejection passed after fixing an empty-serial-file startup race in its test reader.
These were test assertion/reader fixes, not waived guest failures. The final normal
image rebuild, ELF and initramfs inspections passed. This is combined retained and
resumed evidence, rather than a claim that one uninterrupted full wrapper passed.

Results and serial logs are retained under `build/verification`. The
`phase6b4` directory contains `full-results.json`, `results.json`, the initial
`phase0-through6a-part1.log`, `phase6b4-continuation.log`, `phase6b4-final.log`,
`depth-final.log`, the third-hub serial and PS/2 compatibility serial. UEFI at
64 MiB remains the already documented pinned-Limine firmware limitation; supported
BIOS/UEFI memory configurations passed.

| Case | Evidence type | Result |
| --- | --- | --- |
| Direct keyboard and hardware interrupt shell input | QEMU | pass |
| One hub, attach after boot | QEMU UEFI | pass |
| Two hubs, three keyboard unplug/replug cycles | QEMU BIOS | pass |
| Two keyboards; remove either, survivor drives shell | QEMU BIOS | pass |
| Direct/hub hotplug, hub tree reconnect, second controller | QEMU BIOS/UEFI wrapper | pass |
| Full-speed keyboard and high-speed direct path | QEMU wrapper | pass |
| Composite nonzero interface, first keyboard selection, two configurations and SET_PROTOCOL targeting | production parser/enumeration host fixture | pass |
| Multiple USB2/USB3 records, noncontiguous ranges/PSIV | production kernel capability fixtures | pass in boot self-test |
| Malformed descriptor/endpoint/hub/route boundaries | production parser host fixtures | pass |
| Root/hub reset timeout and disappearing child | production topology with hardware doubles | pass |
| TT context ancestry through nested full-speed hub | production topology with hardware doubles | pass |
| Pending report suppression, recursive detach, quarantine | production topology with hardware doubles | pass |
| Third hub rejection | QEMU wrapper | pass |
| Full Phase 0–6B.3 regressions | retained full chain + resumed scopes | pass |

## Limitations and physical coverage

No new physical hardware boot was performed. The owner's previously validated
AMD B550 Phase 6A result is preserved as prior evidence, not claimed for this image.
QEMU hubs are full-speed and do not prove physical high-speed TT scheduling.
Live composite keyboard behavior and correctly sized eight-port hardware hubs need
physical validation. The installed QEMU default eight-port hub emits a short bitmap
and is rejected; positive tests use valid four-port hubs without a vendor quirk.
AC64-clear allocation does not search for low memory if PMM returns a high frame.
SuperSpeed devices/hubs, optional multi-TT alternates, generic HID, mouse, mass
storage, streams, IOMMU and other USB host-controller families remain unsupported.

**USB mouse remains explicitly deferred until the desktop/windowing phase.**
