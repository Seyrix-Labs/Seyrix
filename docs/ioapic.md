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
PCI INTx route. ACPI `_PRT`, AML and PCI interrupt-line guessing are absent.

Normal boots retain PIC/PIT/PS2 and lazy APIC initialization. The focused
`Build.ps1 -Phase6B1` image temporarily routes PIT channel 0 through IOAPIC with
PIC IRQ0/IRQ1 masked. It verifies repeated handler execution, every dispatched
vector's LAPIC EOI, no pending vector after a drain, silence after masking and
exact PMM recovery. A bounded already-posted tail is acknowledged while callback
delivery is gated; it is counted separately from handler executions. A masked
low/level programming fixture checks those bits without asserting an unrelated
source. After proof, PIT periodic generation stops and its vector is quarantined.

No blanket migration of existing IRQs, LAPIC timer, SMP or PCI routing was made.
Actual q35 has one 24-entry IOAPIC in these tests. Multiple non-contiguous GSI
ranges, conflicting ranges, overflow and unsupported counts use the production
model in native fixtures; multi-IOAPIC hardware remains untested.
