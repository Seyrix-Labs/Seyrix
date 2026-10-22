# PCI configuration and device services

The kernel-only `seyrix/pci.h` identifies a function by segment, bus, device and
function. Passive enumeration records vendor/device IDs, class/subclass/prog-if,
header type, already-assigned BAR bases/types, capability validity/locations,
and the selected configuration backend. It performs no PCI configuration
writes. A zero BAR base is reported as unassigned; passive discovery cannot
determine whether that register implements a resource, and every discovered
BAR size remains unknown. Nothing in this interface is exposed to userspace.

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

BAR metadata distinguishes I/O, 32-bit MMIO, 64-bit MMIO, upper halves, current
assignment, and whether a size is known. `pci_probe_bar_size` and
`pci_probe_mmio_bar_size` are explicitly active operations: they temporarily
disable I/O and memory decode, write BAR sizing masks, restore BAR halves and
the command value, and refuse to run while bus mastering is enabled. They are
only for an authorized device-initialization path; they are not used by passive
enumeration. Command writes use 16-bit access so W1C status is never echoed.
Upper-half indices, incomplete wide pairs, reserved types, bad masks,
misalignment and overflow are rejected. Type-zero and type-one headers use
their appropriate BAR counts.

`pci_bar_region` accepts only a size-known resource and validates subranges and
BIRs. `pci_map_bar` takes both the enumerated device and the BAR descriptor
produced by active sizing. It checks the descriptor's assignment and known-size
fields and matches its base/type against the passive BDF entry; it performs no
configuration writes. It rejects unknown sizes, out-of-range subranges, RAM
aliases, unrelated physical page overlap, and virtual mapping
overlap before mapping complete covering pages supervisor-only, NX and
uncached. Page rounding must remain inside the BAR resource, so sub-page BARs
that would expose adjacent bytes are rejected. A request contained in an
existing mapping of the same BDF and BAR returns a borrowed pointer without
creating a second virtual alias; the parent
cannot be unmapped while borrowed views remain. Borrow views carry unique
generation-checked release tokens, so a copied stale handle cannot release a
different live borrow. `pci_unmap_bar` releases leaf mappings. If an unmap
fails partway through, the full interval remains reserved so another mapping
cannot alias residual PTEs; active architecture page tables remain owned
permanently by VMM. If mapping rollback itself cannot prove that all leaf PTEs
were removed, the full interval is quarantined permanently and the uncertain
leaf count is reported conservatively.

Conventional capabilities are validated before locating MSI, MSI-X or PCIe.
The status bit gates traversal. Alignment/range checks and a 64-bit occupied-body
bitmap contain cycles, backward loops, duplicate message capabilities and body
overlap. At most 48 entries can be visited. A backward link between otherwise
disjoint capabilities is legal; a backward cycle is rejected. Known MSI layouts
are bounded through mask/pending fields. Extended PCIe capabilities are deferred.

Interrupt programming belongs to [generic PCI IRQ services](pci-interrupts.md),
not device drivers. Phase6B.3 adds [ACPI PCI INTx routing](pci-routing.md), bounded
AML root/link discovery, bridge swizzling and shared IOAPIC level routes.
