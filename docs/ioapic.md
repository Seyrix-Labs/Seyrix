# IOAPIC foundation

`kernel/arch/x86_64/ioapic.c` uses validated MADT addresses and GSI bases, with up
to eight controllers. Each architectural IOREGSEL/IOWIN window receives a
supervisor/NX uncached mapping. Bases need not be page aligned; the offset is
retained. RAM/kernel/framebuffer overlaps and LAPIC-page aliases are rejected.
There is no fixed controller address or assumed controller count.

Version registers determine redirection counts. The 8-bit selector limits this
backend to 120 entries per controller. `ioapic_model.c` checks address/identity,
GSI overflow and overlaps, and maps GSI to controller/index. All ISO targets must
be covered. Discovery validates the entire topology before masking entries.
Mappings roll back if discovery fails; mask-verification failures quarantine the
mapped backend instead of releasing partially configured hardware.

Routes allocate generic vectors. Hardware entries stay masked while destination,
vector, polarity and trigger bits are programmed and read back. Destination is
the BSP LAPIC ID in physical/fixed-delivery mode. Hardware unmasks only after
software dispatch is ready. LAPIC EOI acknowledges these vectors; PIC EOI is not
used. Route duplication, unmapped GSIs, in-flight delivery/remote IRR and owner
mismatch fail closed. Callback mutation is rejected. Removal masks hardware,
requires quiet delivery/remote IRR state, then removes/quarantines the handler.
Unpublished routes can release their vector; published ones retain tombstones.

`ioapic_request_isa` applies MADT source overrides; absent overrides use the ACPI
ISA high/edge identity defaults. This rule is specific to ISA and supplies no
PCI INTx route. PCI uses separately resolved ACPI `_PRT`/link resources; see [pci-routing.md](pci-routing.md).

Normal boots retain PIC/PIT/PS2 and lazy APIC initialization. The focused
`Build.ps1 -Phase6B1` image temporarily routes PIT channel 0 through IOAPIC with
PIC IRQ0/IRQ1 masked. It verifies repeated handler execution, every dispatched
vector's LAPIC EOI, no pending vector after a drain, silence after masking and
exact PMM recovery. A bounded already-posted tail is acknowledged while callback
delivery is gated; it is counted separately from handler executions. A masked
low/level programming fixture checks those bits without asserting an unrelated
source. After proof, PIT periodic generation stops and its vector is quarantined.

No blanket migration of existing ISA IRQs, LAPIC timer or SMP was made.
Actual q35 has one 24-entry IOAPIC in these tests. Multiple non-contiguous GSI
ranges, conflicting ranges, overflow and unsupported counts use the production
model in native fixtures; multi-IOAPIC hardware remains untested.


## Shared PCI level routes

Phase 6B.3 adds 32 bounded shared groups, each with eight owner/callback/context
registrations. A group's controller ownership and dynamic vector are exclusive
to that group. Joining requires matching GSI, polarity and level mode; a route
owned by an exclusive caller cannot become shared. MSI/MSI-X never join groups.
Owners start disabled; unmask considers all enabled members. Registration,
masking and removal run with IRQs saved and reject callback mutation. The BSP
single-CPU model guarantees no callback remains running when removal returns.

The dispatcher checks each enabled owner's claimed callback, records total,
claimed and unclaimed dispatches, then returns to generic `irq_dispatch`, which
issues one LAPIC EOI after the entire sequence. Level sources must be deasserted
by device handling before EOI. `ioapic_shared_accounting` snapshots these counts,
registrations, enabled owners, storm state and generic EOI count with IF clear.

Unclaimed consecutive dispatches log at 1, 16, 256 and 1024, with at most four diagnostics per group lifetime. After 1024
consecutive misses the hardware GSI is masked to contain a stuck level source;
one claimed interrupt resets the streak. An explicit owner unmask resets the
storm gate, so recovery remains possible. This is containment, not automatic
permanent device removal. Normal keyboard tests require zero unclaimed events.

Removing one member preserves the remaining owners. Last removal masks hardware,
checks delivery/remote-IRR quiescence, and releases an unpublished vector or
quarantines a published vector. Published group storage remains a tombstone;
unpublished groups can be reused. No PMM allocation occurs for registration.
Host tests run production IOAPIC/IRQ code against a register model; QEMU tests
separately assert real device delivery, avoiding synthetic-only evidence.
