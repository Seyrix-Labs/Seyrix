# Generic PCI interrupt ownership

`pci_request_interrupt(device, handler, context, allowed, &handle)` centrally
prefers MSI-X, then MSI, then the existing exclusive PIC INTx fallback. Mode bits
allow tests to constrain the choice. A request returns a masked opaque handle;
`pci_interrupt_enable` follows publication of the driver's rings and device state.
`pci_interrupt_disable` masks the device before software dispatch.
`pci_release_interrupt` disables the device, removes dispatch and unmaps its
MSI-X table pages. Duplicate device ownership and double enable/release are rejected.
Mutations from an IRQ callback are rejected. Handles are bounded to 32 lifetime
allocations; released handles remain tombstones so stale pointers cannot release
a new allocation. Exhaustion fails explicitly. Unpublished vectors can be
reclaimed; published vectors are quarantined for late-message acknowledgement.

`pci_request_interrupt_ex` additionally accepts up to eight protected MMIO ranges.
Drivers describe their own register regions; the PCI layer checks that a table
or PBA cannot overlap those ranges. `pci_interrupt_quiesce` validates and disables
inherited firmware message interrupts before device initialization.

MSI-X uses a validated conventional capability, 1-2048 entries, valid memory BAR
BIRs, bounded table/PBA offsets and non-overlapping physical regions. Generic BAR
mapping covers all table pages. Setup disables MSI-X under function mask, masks
all entries, allocates one dynamic vector, programs entry zero with BSP LAPIC
address/data, verifies readback, and enables the capability under function mask.
Enable unmasks entry zero before clearing function mask. Failures disable the
capability, keep entries masked, unmap table pages and reclaim the unpublished
vector. MSI is attempted next when permitted.

MSI supports 32/64-bit message addresses, optional mask/pending layout and valid
multiple-message-capable encoding, but uses one message (MME=0). Address/data
writes precede enable; 16-bit data/control writes preserve adjacent fields and
unrelated control bits. Mask-capable devices start with all supported messages masked, preserve reserved mask bits, and unmask only message zero. Release clears enable before unregistering dispatch.

LAPIC address formatting and vector allocation are generic. The handle owns its
PCI association, dispatch registration, programming state and MSI-X mapping.
Accounting records live/released handles, quarantined vectors, live table pages
and permanently resident architecture page-table frames. Config mappings and
BAR mappings have separate counters. Capability snapshots use bounded stack
storage and require no mappings or heap allocations.

Legacy INTx remains limited to an assigned pin/line 3-15 (excluding 8 and 13)
that is currently masked and available for exclusive PIC registration. Firmware
Interrupt Line is only the existing platform hint; this is not a general route
proof. **ACPI _PRT, AML, PCI link devices and IOAPIC-backed PCI INTx routing were
not implemented.** They belong to Phase6B.3.

Focused tests inject generic dispatch frames to distinguish ownership and late
vector handling, and use test-only configuration shadows for malformed layouts
and function-mask enable failure. Production builds contain no shadow backend.
Existing dual-xHCI USB tests separately prove real controller hardware IRQs,
independent ISR counts, shell input and exact resource recovery.


Disable operations verify capability/INTx/table-mask readback before recycling a
vector. If a device cannot be disabled, release reports failure, leaves dispatch
software-masked and retains ownership/mappings for a later safe retry. Enable is
rejected until a successful disable clears that failure state. Failed setup with
an unverifiable stop quarantines its vector instead of recycling it.

The CRT-free Windows host fixture links the production PCI IRQ implementation and
uses a two-entry MSI-X table starting at BAR offset 0xFF8. Programming crosses the
4 KiB boundary, while mapping and function-mask failures leave the other device
usable and reclaim the unpublished vector. This isolates the programming path;
QEMU independently verifies actual device mappings and interrupt delivery.
