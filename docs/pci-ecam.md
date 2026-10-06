# PCIe ECAM

Validated ACPI MCFG allocations retain the firmware bus-zero base, segment and
inclusive first/last bus. The Phase6B.1 parser rejects malformed lengths,
misaligned bases, reserved fields, reversed ranges, physical overflow and
ambiguous segment/physical overlaps. Configuration selection additionally checks
the CPU physical-address limit and rejects overlap with non-reserved boot memory.

For access, normalize the firmware base to the first bus:

```
allocation_base = firmware_base + (start_bus << 20)
physical = allocation_base + ((bus - start_bus) << 20)
                           + (device << 15)
                           + (function << 12)
                           + register_offset
```

The helper validates segment identity, bus coverage, device <=31, function <=7,
4 KiB configuration bounds, natural alignment and full access width. Its synthetic
nonzero-segment/nonzero-start-bus fixtures verify the complete address. Drivers
never choose a port versus MMIO backend. Covered buses use ECAM; segment-zero
uncovered buses use mechanism #1 with a 256-byte limit. No legacy access exists
for a nonzero segment.

The fixed 2 MiB configuration window has one remappable scratch page for absent
functions and up to 511 retained discovered-function pages. Its page-table
foundation is established after ACPI discovery, before USB PMM accounting.
Retained pages allow an existing driver to disable bus mastering in an error ISR
without allocating/remapping memory. An ISR cannot create a new mapping.
All pages use VMM device mappings: supervisor writable, NX and PAT uncached.
Mappings/page tables have architecture lifetime; physical MMIO pages are never
allocated or freed through PMM. The scratch page is serialized with IF clear.
The cache is bounded; broader systems exceeding the retained-function capacity
need a larger cache or a different interrupt-safe configuration policy.

`Build.ps1 -PciLegacy` disables ECAM selection for regression tests without
changing parsed firmware state. The focused suite checks BIOS/UEFI q35, compares
all conventional configuration dwords with mechanism #1, exercises 8/16/32-bit
reads and same-value writes to noncritical registers, and discovers two functions
of a multifunction xHCI device. Malformed firmware fixtures remain in Acpi.ps1.
