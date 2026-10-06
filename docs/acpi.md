# ACPI foundation

The parser in `kernel/firmware/acpi.c` is independent of physical mapping and
hardware writes. It accepts a range-checking mapper and publishes a platform
snapshot only after the whole root graph validates. Failed discovery leaves the
caller's output unchanged. No AML interpreter or power management is present.

RSDP signature and both applicable checksums are checked before following its
pointers. ACPI 1.0 uses RSDT; revision 2 or later prefers a nonzero XSDT. An invalid
advertised XSDT is rejected rather than hidden by fallback to RSDT. All root child
tables require valid headers, bounded lengths and checksums, including unfamiliar
signatures. Null, overflowing, repeated and root/self pointers are rejected.

MADT parsing records the LAPIC address, PC-AT compatibility flag, up to eight
IOAPICs and sixteen ISA source overrides. Known entry sizes, reserved polarity
and trigger encodings, duplicate source overrides, conflicting override targets,
duplicate IOAPIC identities and address alignment are validated. Unknown entry
types are skipped using their validated lengths. The LAPIC address override is
supported. Processor and NMI records are structurally checked but are not yet
used to select destinations or program NMI routing. The BSP destination comes
from the local APIC ID register. IOAPIC discovery reads redirection counts and
rejects overlapping/overflowing GSI ranges before programming any entries.

MCFG parsing records up to sixteen allocations, including nonzero segments and
nonzero first buses. It rejects malformed entry lengths, reserved fields,
reversed bus ranges, physical-range overflow and overlapping bus/physical
allocations. This does **not** enable ECAM configuration access yet. The base
addresses bus zero; a future accessor must add the actual bus number.

Bounds: individual SDTs are limited to 1 MiB, RSDP to 4 KiB, and roots to 256
children. Excessive firmware data fails closed.

Phase6B.1 fixed the original mapper's assumption that all non-ROM reserved memory
was inaccessible MMIO. BIOS q35 supplied RSDP at 0xf52d0 and an unaligned RSDT at
0x07fe22f9 in reserved RAM. Limine base revision 3 and Seyrix-owned HHDM omitted
that reserved region, so the old mapper rejected a valid table header.

`acpi_boot.c` now uses a separate 64 MiB firmware mapping window at
0xffffffffa9000000. Every requested byte must be covered by reserved,
ACPI reclaimable/NVS or bootloader memory; usable, kernel/module, bad memory,
framebuffer, gaps, oversized ranges and CPU physical-address overflow are
rejected. Reserved memory is accepted for firmware-provided table graph ranges,
not scanned speculatively. Firmware address/length checks are separate from
signature/checksum validation; the latter was not weakened. The initial header
view permits obtaining the bounded full length before following child pointers.

The first physical page is rounded down and the complete last page included,
including unaligned starts and page crossings. All views are read-only,
supervisor/NX; their permissions and physical translations are queried after
mapping. Normal RAM cache attributes agree with existing direct aliases.
Bounded views remain valid until discovery returns. Only the parsed snapshot
is retained in Seyrix-owned static storage; all firmware leaf mappings are then
removed on success or failure. Required VMM page-table frames remain permanently
owned, just as other VMM subtrees do. Observed discovery retains one such frame.
ACPI memory is never returned to PMM. Failure retains legacy backends.

Limine base revision 3 returns a physical RSDP even though the bundled older C
header represents the field as a pointer. The boot handoff records that physical
address and discovery happens after Seyrix builds its own page tables.

Run `tests/Acpi.ps1` for production-parser tests via a freestanding native DLL.
The fixtures cover valid RSDT/XSDT, bad signatures/checksums, overflowing and
inaccessible pointers, truncated MADT, invalid IOAPIC records, conflicting
overrides, malformed MCFG, nonzero segment/bus records and unchanged output on
rejection. Fixtures also cover unaligned/page-spanning SDTs and the production
IOAPIC GSI range model. `tests/Phase6B1.ps1` separately boots actual BIOS/UEFI q35,
dumps firmware and kernel state with QMP, and compares the independent decodes.
MCFG discovery is verified; ECAM configuration access remains deferred.

Sources: [ACPI table definitions](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html),
[Limine base revisions and RSDP handoff](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md).
