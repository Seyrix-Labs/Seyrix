# PCI configuration and device services

The kernel-only `seyrix/pci.h` identifies a function by segment, bus, device and
function. Enumeration also records vendor/device IDs, class/subclass/prog-if,
header type, BAR addresses/types, capability validity/locations and the selected
configuration backend. BAR sizes are obtained explicitly, rather than probing
all devices during discovery. Nothing in this interface is exposed to userspace.

`pci_config_read8/16/32` and `pci_config_write8/16/32` return success separately
from the value. They reject invalid BDFs, alignment and boundary-spanning accesses.
The old aligned `pci_read`/`pci_write` adapters remain for existing callers.
ECAM is preferred for a validated MCFG allocation; mechanism #1 is the fallback
for segment zero only. Nonzero segments without ECAM fail explicitly. See
[pci-ecam.md](pci-ecam.md).

Enumeration begins at segment-zero bus zero, follows configured PCI bridges using
a bounded 256-bus queue and visited set, and scans firmware-declared MCFG bus
ranges. It does not scan all 256 legacy buses indiscriminately. Function zero's
multifunction flag controls functions 1-7, and vendor ID FFFF marks absence.
Segments remain distinct. Phase6B.3 also starts enumeration at validated ACPI
root bus numbers, including segment-zero roots without MCFG. Nonzero segments
still require ECAM configuration access.

BAR metadata distinguishes I/O, 32-bit MMIO, 64-bit MMIO and prefetchability.
`pci_get_bar`/`pci_mmio_bar` size assigned BARs with IF disabled and decoding/mastering
temporarily disabled, restoring original BAR halves and command. Command writes
use 16-bit access so W1C status is never echoed. Upper-half indices, incomplete
wide pairs, reserved types, bad masks, misalignment and overflow are rejected.
Type-zero and type-one headers use their appropriate BAR counts.
`pci_bar_region` validates subranges and BIRs; `pci_map_bar` maps complete covering
pages supervisor-only, NX and uncached, including a range crossing a page boundary.
RAM/kernel/framebuffer aliasing is rejected. `pci_unmap_bar` releases leaf mappings;
active architecture page tables remain owned permanently by VMM.

Conventional capabilities are validated before locating MSI, MSI-X or PCIe.
The status bit gates traversal. Alignment/range checks and a 64-bit occupied-body
bitmap contain cycles, backward loops, duplicate message capabilities and body
overlap. At most 48 entries can be visited. A backward link between otherwise
disjoint capabilities is legal; a backward cycle is rejected. Known MSI layouts
are bounded through mask/pending fields. Extended PCIe capabilities are deferred.

Interrupt programming belongs to [generic PCI IRQ services](pci-interrupts.md),
not device drivers. Phase6B.3 adds [ACPI PCI INTx routing](pci-routing.md), bounded
AML root/link discovery, bridge swizzling and shared IOAPIC level routes.
