# USB keyboard and hub path

Phase 6B.4 keeps PCI discovery and interrupt delivery in the existing generic
layers. Each xHCI controller owns a static eight-device pool, root-port protocol
records, command/event rings and its PCI IRQ handle. Two controllers are supported.
USB2 low/full/high speeds are translated from each Supported Protocol PSI table;
PSIV is kept separately from the USB speed category used to validate descriptors.
USB3 groups and arbitrary valid port ranges coexist without preventing USB2 input.

Enumeration uses Enable Slot, Address Device, speed-specific EP0 packet sizes,
and Evaluate Context when full-speed EP0 advertises a larger packet. Device
configuration count is limited to eight. Configurations are inspected in descriptor
order; a malformed configuration fails closed. The first configuration containing
a valid alternate-zero HID Boot Keyboard interface is selected. The first matching
interrupt IN endpoint wins, even when the keyboard interface is not interface zero
or other interfaces/endpoints precede it. One keyboard interface is enabled per device.

Device-class-nine USB2 hubs are configured through their validated hub interface
and descriptor. Root hub plus one nested external hub reaches a keyboard at depth
two. See [hub requests, routes and TT ancestry](usb-hubs.md). Hubs retain independent
interrupt IN buffers; report completion requests deferred port work. A sleeping
worker also checks root/hub ports every 250ms to recover missed notifications.
There is no transfer-completion polling in a normal image. The TTY keyboard worker
is independent of hub waits. Runtime attach, detach and replug use the same bounded
enumeration path as boot, with unsupported devices attempted only once per connection.

Configuration bodies are limited to 4096 bytes. Returned size must equal wTotalLength.
Each descriptor fits the remaining body and has nonzero length. Interface/endpoint
lengths, alternate duplicates, interface counts, endpoint counts/address duplicates,
reserved address/attribute bits, packet sizes, polling intervals and HID descriptor
subdescriptor bounds are checked. Hub descriptor length includes both complete
port bitmaps; zero, excessive or truncated port descriptions are rejected.

Ownership is explicit: six DMA pages per pool object hold input/output contexts,
control buffer, report buffer, control ring and interrupt ring. All 48 pages are
reserved before the interactive PMM baseline, including on an empty controller.
Stop Endpoint first cancels an armed Running interrupt ring, with its forced stopped
transfer event consumed before command completion. A successful Disable Slot removes the DCBAA entry and returns the inactive object
to its reusable controller-owned pool. Hardware-referenced pages are zeroed only
when a retired object is reattached. A command timeout fails the controller; an
uncertain slot remains quarantined and cannot be reused. ISR work never allocates,
frees, issues blocking hub requests or runs shell work. See [xHCI](xhci.md).

Supported limits: two controllers; eight objects per controller (hubs count);
eight downstream ports per hub; two hub tiers; eight configurations; alternate
setting indices below 32 for descriptor validation. SuperSpeed hubs/HID,
other host controller types, generic HID, UAS and unrelated Phase 6
subsystems remain unsupported. USB mouse remains deferred until desktop/windowing.

Phase7C.2 introduced BOT/SCSI storage on USB2 and direct SuperSpeed roots.
Phase8A removes its writable/flushable SCSI path and adds read-only MBR fallback.
The current implementation and safety boundaries are in the
[Phase 8A read-only report](phase8a-usb-mass-storage-readonly.md); the earlier
[Phase 7C.2 report](phase7c2-usb-storage-report.md) records the original
implementation and QEMU matrix.
