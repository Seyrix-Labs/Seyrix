# BSP local APIC foundation

`kernel/arch/x86_64/lapic.c` is a lazy single-CPU architecture backend. It detects
APIC/x2APIC through CPUID, validates IA32_APIC_BASE reserved bits/BSP state and
CPU physical width, and checks the base against MADT when validated MADT exists.
`physical.c` supplies the same CPU physical-width check to firmware mapping.

An existing enabled x2APIC mode is retained and accessed with MSRs. Otherwise
xAPIC uses one writable, supervisor/NX, uncached MMIO page and the APIC enable
bit. No unsafe transition from x2APIC to xAPIC is attempted. The BSP ID comes
from the APIC ID register. IDs above 255 fail closed for conventional MSI and
physical IOAPIC destinations; interrupt remapping and SMP remain absent.

TPR readback and priority zero are supported. SVR uses reserved vector 0xff;
spurious interrupts do not EOI. Device vectors share the generic IRQ allocator
with MSI/MSI-X. PIT remains the clock; LAPIC timer/performance/thermal/error LVTs
are masked. LINT0 retains ExtINT virtual-wire PIC delivery, and firmware LINT1
NMI programming is preserved. MADT NMI routing is not newly configured.

Mappings have architecture lifetime, not xHCI lifetime. Failures before LVT
setup restore the APIC enable state and remove newly created leaf mappings;
VMM page-table frames remain owned. No active APIC storage is freed. Historical
`USB IRQ: LAPIC` diagnostics are retained because Phase6A tests assert them;
the subsystem/API and ownership are generic.

## Generic vectors

The generic allocator resides in `kernel/interrupts/irq.c`, outside device
drivers. `irq_allocate_vector` and `irq_claim_vector` share exclusive ownership,
handler/context and acknowledgement state. `irq_allocate_message` remains the
compatible MSI wrapper. Safe device range: 0x50–0xef, excluding INT128 at 0x80
(159 vectors). Exceptions, PIC 0x20–0x2f, existing unused architecture vectors,
0xf0–0xfe and spurious 0xff stay outside the pool.

New allocations are masked. Registration rejects duplicate vectors, invalid
owners/handlers, reserved vectors and callback mutation. Exhaustion returns
false. `irq_release_vector` recycles only unpublished, masked allocations with
the correct owner and no LAPIC IRR/ISR bit. Once enabled, removal clears the
callback and permanently quarantines the vector. A late posted message is
acknowledged without reaching a new owner. This conservative release policy
retains Phase6A safety and does not claim arbitrary live-vector recycling.

Focused guest tests exhaust/release all 159 vectors, reject every reserved
vector and duplicates, check TPR/spurious behavior, and prove hardware ISR/EOI
counts. Current QEMU runs use xAPIC, BSP ID zero; x2APIC detection/retention is
implemented but active x2APIC hardware was not exercised.

Phase6B.2 PCI IRQ handles consume this same allocator and BSP MSI-address helper.
Devices no longer format messages themselves. Releasing a published PCI handle
removes dispatch while retaining the vector quarantine; unpublished allocations
are reclaimed. Modern PCI INTx routing is still deferred to Phase6B.3.
