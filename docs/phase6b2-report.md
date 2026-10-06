# Phase6B.2 implementation and verification report

Status: implementation delivered; full acceptance verification is in progress.
This report will be updated with the completed run results. Phase6B remains
incomplete because modern PCI INTx routing is outside this subphase.

## Files created

- kernel/drivers/pci_irq.c: generic interrupt allocation, programming and lifetime.
- kernel/drivers/pci_mapping.c and kernel/include/seyrix/pci_mapping.h: reusable BAR mappings.
- kernel/drivers/phase6b2_test.c: production-path runtime and focused negative fixtures.
- tests/Phase6B2.ps1: complete prior regression chain and focused backend/IRQ verification.
- tests/Pci.ps1, pci_host.c and pci_host.py: CRT-free Windows production-path MSI-X page-crossing fixtures.
- docs/pci-ecam.md, docs/pci-interrupts.md and this report.

## Files modified for this subphase

- kernel/arch/x86_64/pci.c: width-specific ECAM/mechanism-1 configuration abstraction.
- kernel/drivers/pci.c and kernel/include/seyrix/pci.h: identity, enumeration, BAR/capability/IRQ APIs.
- kernel/drivers/usb/xhci_irq.c, xhci_internal.h and xhci.c: generic PCI consumers and failure release.
- kernel/core/main.c: architecture configuration-window setup and focused test entry.
- scripts/Build.ps1: new sources, Phase6B2 and PciLegacy switches.
- README.md and docs/pci.md, apic.md, xhci.md, architecture.md, roadmap.md, verification.md and usb-interrupts.md.

The repository already contained substantial uncommitted Phase0-6B.1 work.
Those changes were preserved. No existing test assertions were weakened.

## Architecture and backend selection

Configuration operations return a boolean plus a width-specific value. Device,
function, offset, alignment, access width and segment coverage are validated.
ECAM uses normalized allocation base plus `(bus-start_bus)<<20`, `device<<15`,
`function<<12` and register offset. The unchanged MCFG parser stores the firmware
bus-zero base; normalization preserves its Phase6B.1 behavior. CPU physical bounds
and boot-memory alias checks precede activation. Mechanism #1 is the fallback for
uncovered segment-zero buses, never for nonzero segments.

Configuration pages use a fixed supervisor-only, NX, uncached window. One scratch
page scans absent functions, with retained pages for discovered functions. Page
tables are prepared before USB resource baselines. Enumeration uses a bounded
queue with per-segment visited state, configured bridges, declared MCFG ranges,
multifunction flags and vendor-ID absence checks. Device objects include segment/
BDF, IDs, class tuple, header, backend, BAR metadata and capability validity.

## Capability walker and BAR design

The conventional capability walker checks status, alignment and bounds, permits
legal nonmonotonic links, and rejects cycles, duplicate message capabilities and
overlapping/truncated known bodies with an occupied bitmap and 48-entry bound.
MSI/MMC/masking layouts are checked. A generic locator also supports PCIe capability
lookup; extended PCIe capability traversal is deferred.

BAR services support I/O, 32/64-bit memory and prefetchable metadata, reject upper
halves/malformed pairs/overflow, and preserve original command/BAR values while
sizing. Mapped BAR subranges use complete supervisor NX/UC pages; failures remove
leaf mappings. VMM page-table frames have explicitly documented permanent lifetime.

## Generic IRQ API and message programming

Opaque handles own the PCI association, allocated vector, dispatch, programming
state and MSI-X table mapping. Central preference is MSI-X, MSI, then the existing
exclusive PIC INTx fallback. Caller mode constraints support tests. Requests start
masked; enable follows device-ring publication. Quiesce handles inherited messages.
Protected driver register ranges prevent MSI-X table/PBA aliasing with registers.

MSI-X validates BIR, entry count and bounded table/PBA regions; masks entries before
programming one BSP LAPIC vector; verifies readback and enables under function
mask; explicit enable removes entry/function masks. Rejection rolls back mappings
and unpublished vectors. MSI handles 32/64-bit addresses and optional per-vector
masking, sets MME=0, preserves unrelated control/data/mask bits and disables before
handler removal. Resource failures return safely. Published vectors are retained
in quarantine to acknowledge late messages; unpublished vectors can be recycled.
Released handle records remain tombstones to reject stale/double release.

## xHCI refactor

xHCI now describes controller register ranges, requests a generic PCI interrupt,
publishes its existing DMA rings, and enables the handle. Generic PCI code owns
capabilities, vector allocation, destination formatting and message programming.
xHCI retains controller acknowledgement and event-ring mechanics. BAR mappings
also use the generic mapper. Initialization failure releases the IRQ handle after
masking/quiescing, while retaining the prior conservative DMA quarantine policy.
No USB protocol expansion was added.

## Verification and resource results

Initial focused BIOS runs at 64/128/256 MiB passed ECAM/configuration comparison,
multifunction discovery and dual generic MSI/MSI-X ownership/dispatch/release.
Unchanged dual-controller USB tests passed distinct MSI-X vectors, real controller
ISR counts, shell input and exact PMM recovery. Expanded rollback/layout/resource
fixtures and the full regression wrapper are awaiting final recorded results.

Runtime comparisons cover all conventional dwords, including IDs/class/BARs and
capability locations. Safe same-value writes verify adjacent fields. Synthetic
configuration shadows are compiled only in focused test builds; normal kernels
contain no fixture backend. Ownership tests inject dispatch frames, while existing
USB tests independently establish physical interrupt delivery. Resource checks
count live table/BAR/config mappings, permanent architecture table frames, handle
tombstones and quarantined vectors. Capability snapshots require no mapping/heap.

## Known limitations and stop boundary

- Single BSP, xAPIC behavior follows the existing architecture; SMP is deferred.
- At most 511 discovered configuration pages and 32 lifetime IRQ handle records.
- One message/vector per function; no MSI/MSI-X multi-vector dispatch.
- Nonzero segments/start buses have exact synthetic address validation; physical
  nonzero-segment systems are not claimed as verified hardware.
- Legacy root-bus discovery starts at bus zero plus configured bridges. ACPI host
  bridge AML discovery is not implemented.
- Published vectors and VMM page tables intentionally have architecture lifetime.
- Pinned Limine's 64 MiB UEFI pre-kernel failure is unsupported, not a Seyrix pass.
- Physical hardware USB acceptance remains separate from QEMU verification.

**ACPI _PRT, AML interpretation, PCI interrupt-link devices and generic IOAPIC-backed
PCI INTx routing were NOT started.** They remain Phase6B.3. Hubs, mouse, storage,
networking, SMP, GUI/audio and all other excluded subsystems were not added.

