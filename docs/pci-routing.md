# PCI INTx firmware routing

`acpi_routing.c` builds an immutable routing namespace from DSDT/SSDT before boot
firmware mappings are released. Root bridges have PNP0A03 or PNP0A08 `_HID`,
optional `_SEG`/`_BBN` (ACPI zero defaults), a namespace node and an optional
fixed bus range from `_CRS`. Segment IDs are 16-bit; roots and bus numbers are
not restricted to zero. Overlapping roots in one segment are rejected rather
than selected by order. A root lacking `_CRS` conservatively covers through 255.

A `_PRT` is a Package of four-element Packages:
`{ Address, Pin, Source, SourceIndex }`. Address encodes device in bits 31:16
(0..31) and function in bits 15:0 (0..7 or FFFF wildcard). Pin is 0..3 for
INTA..INTD. Source integer Zero or empty string means SourceIndex is a direct
GSI, using PCI level/low/shareable defaults. A NameString reference or relative/absolute
string path identifies a PNP0C0F link; SourceIndex selects its `_CRS` resource
descriptor. Assigned link resources supply GSI, trigger, polarity and sharing.
A link is never reprogrammed. Duplicate rows, wildcard/exact overlaps and
incompatible descriptions of the same GSI fail closed. UINT32_MAX is not a GSI;
actual GSI membership is validated against discovered IOAPIC ranges at setup.

`pci_resolve_intx` identifies the containing ACPI root, walks configured PCI
bridge secondary-bus relationships with a 32-function ancestry bound, and maps
bridge `_ADR` objects from root to leaf. Ambiguous parents and cycles fail.
Starting on the endpoint bus, it first tries that scope's routing table. When
crossing to a parent bus, the one-based pin rotates as:

```
parent_pin = ((child_pin - 1 + child_device_number) % 4) + 1
```

At the next level the bridge's device/function identifies the `_PRT` row. This
repeats across multiple bridges; function number does not change rotation.
A nearer bridge `_PRT` is used before root-table swizzling. Missing namespace
bridge nodes allow ascent; no topology or chipset addresses are hard-coded.

The PCI configuration Interrupt Pin byte (3D) supplies identity: 0 has no INTx,
1..4 are valid, other values fail. Interrupt Line (3C) supplies no routing data.
The cache holds 128 successful segment/bus/device/function/pin resolutions;
firmware `_PRT` entries are already evaluated once. Topology is boot-static;
no hotplug or runtime invalidation is supported. Cache reset is boot-only.

Diagnostics record BDF, pin, ACPI root/table/source, GSI, trigger/polarity,
IOAPIC chip/entry and vector. Vendor/device IDs do not select routing policy.
See [AML subset](acpi-aml.md), [PCI IRQ API](pci-interrupts.md) and
[IOAPIC ownership](ioapic.md).

The unsafe Interrupt Line PIC fallback was removed. With the currently supported
APIC-mode namespace there is no separately validated PIC routing/ELCR contract;
failed firmware/IOAPIC resolution rejects INTx instead of attempting PIC delivery.
PIC/PIT/PS2 continue using their existing ISA paths. Supporting firmware's PIC
routing model is deferred until that contract can be validated independently.


## Firmware fixture method

The live matrix keeps QEMU's FADT, MADT, MCFG and actual PCI hardware. For direct
and negative routing fixtures only, a loopback TCG GDB stub pauses at the kernel's
`acpi_init` entry. The test reads the real RSDP/FADT graph, verifies original
DSDT signature/checksum and allocation size, installs a smaller checksummed
fixture DSDT in that same firmware allocation, verifies physical readback,
removes the breakpoint and resumes. No kernel code, route cache, PCI registers,
IOAPIC registers or interrupt counts are patched. This makes the production
firmware parser consume each fixture, while actual xHCI commands and USB HID
traffic still produce interrupts. Default link and bridge tests use untouched
QEMU firmware. `qemu_routing_inject.py` contains the bounded injection procedure;
production builds have no routing-fixture branch. See QEMU's
[GDB physical-memory interface](https://www.qemu.org/docs/master/system/gdb.html#examining-physical-memory).
