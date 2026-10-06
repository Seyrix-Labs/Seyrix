# Phase6B.1 verification report

Status: **Phase6B.1 complete on supported pinned-bootloader targets**. The full
Phase0–6A regression chain passed. UEFI at 64 MiB remains a documented pre-kernel
bootloader limitation; it is not a successful boot. Phase6B remains incomplete.

## Root cause and fix

The original mapper only allowed reserved memory in the BIOS ROM window.
A live BIOS q35 diagnosis supplied RSDP 0xf52d0 and unaligned RSDT 0x07fe22f9;
the latter was reserved RAM outside HHDM. The mapper rejected its 36-byte header.
The parser itself was not at fault.

Firmware graph ranges now use a separate read-only, supervisor/NX mapping window.
Requests check CPU physical width, memory-map coverage, arithmetic and size bounds.
Page alignment includes every page covering unaligned or spanning tables. Views
remain stable until discovery finishes, then are removed; parsed MADT/MCFG state
is retained in Seyrix-owned storage. All signatures/checksums/length checks remain.
See [acpi.md](acpi.md).

## LAPIC, IOAPIC and vectors

The BSP LAPIC backend validates CPUID/IA32_APIC_BASE and its MADT address, supports
xAPIC MMIO and detection/retention of existing x2APIC, exposes ID/TPR/EOI/pending
state, and reserves spurious vector 0xff. It preserves PIC virtual wire and PIT.
The eight-bit destination limit is explicit; no SMP or interrupt remapping exists.
Historical Phase6A diagnostic strings remain compatible with its tests.

MADT-selected IOAPICs use uncached supervisor/NX mappings. Version registers supply
entry counts; the full topology must pass GSI overlap/overflow/count checks before
entries are masked. Routes apply polarity/trigger flags, program/read back masked
entries, and use BSP physical destinations with dynamically allocated vectors.
ISA overrides apply only to ISA; no PCI route is inferred. Failure rolls back
unpublished mappings or quarantines partially masked hardware.

The generic IRQ subsystem shares 159 device vectors (0x50–0xef excluding 0x80)
across IOAPIC and existing MSI/MSI-X. Ownership, dispatch and exhaustion are
tracked. Reserved/duplicate claims fail. Unpublished quiet vectors release;
published vectors quarantine on removal to absorb late messages safely.
See [apic.md](apic.md) and [ioapic.md](ioapic.md).

## Measured firmware and runtime results

| Configuration | Result |
| --- | --- |
| BIOS q35, 64/128/256 MiB | PASS: RSDP/RSDT/MADT/MCFG and IOAPIC runtime |
| UEFI q35, 128/256 MiB | PASS: RSDP/XSDT/MADT/MCFG and IOAPIC runtime |
| UEFI q35, 64 MiB | UNSUPPORTED: pinned Limine stops before Seyrix entry |
| BIOS 128 MiB, no COM1 | PASS: direct guest-memory state, framebuffer artifact |
| BIOS 128 MiB, no VGA | PASS: parsed state and interrupt runtime |
| Native malformed ACPI/GSI model fixtures | PASS |
| Complete previous Phase0–6A chain | PASS |

The 64 MiB UEFI failure persists without VGA. Limine v10's memory initialization
reserves 64 MiB for firmware before loading the kernel, explaining this pre-entry
allocation failure. It is recorded separately and never counted as a Seyrix pass.
The loader pin and firmware are unchanged. Source:
[Limine v10 memory initialization](https://github.com/Limine-Bootloader/Limine/blob/v10.x/common/mm/pmm.s2.c).
A source copy and the failed boot transcript are saved with the focused evidence.

Each successful boot independently compares QMP-dumped RSDP/root/MADT/MCFG bytes
with the kernel's fixed-width guest-memory snapshot. Assertions inspect actual
parsed state and register-derived IOAPIC counts, not just printed diagnostics.
Observed MADT: LAPIC 0xfee00000; IOAPIC ID 0, address 0xfec00000, GSI base 0,
version 0x20, 24 redirection entries. ISO IRQ0 maps to GSI2, high/edge; IRQ5/9/10/11
map to matching GSIs, high/level. These are observations, not code constants.
MCFG segment 0 covers buses 0–255; ECAM is not used. BSP is xAPIC ID zero.
Active x2APIC and multiple-IOAPIC hardware remain unexercised.

PIT channel 0 is temporarily routed through the discovered IOAPIC while PIC timer
and keyboard lines are masked. Successful runs produced 23–24 handler calls,
matching dispatched-vector/LAPIC EOI counts, followed by masked silence with no
pending vector or interrupt storm. Tests permit a separately bounded already-posted
acknowledgement tail at the mask boundary; every dispatched vector still requires
an EOI. Polarity/level programming is also read back while masked. The periodic
source stops and its published vector becomes a tombstone afterward. The final
seven successful configurations each recorded 23 handler calls, 23 dispatched
vectors and 23 EOIs, with no additional delivery after masking.

## Resource effects

Observed ACPI discovery retains one permanently owned VMM page-table frame and
removes all firmware leaf views (BIOS two pages; UEFI eight pages in these runs).
Lazy xAPIC/IOAPIC initialization retains one additional VMM page-table frame.
Active MMIO mappings have architecture lifetime; firmware pages remain reserved.
After this baseline, vector exhaustion/release and route creation/removal use no
PMM pages and recover exactly. The test snapshot checks baseline == final.
No DMA, USB rings/buffers, process or handle ownership was changed.

Evidence: `build/verification/phase6b1/<configuration>/` contains firmware dumps,
`state.bin`, `results.json`, serial/QEMU logs and unsupported-target records.
The complete regression transcript is `build/phase6b1-regressions.log`.
The final wrapper exited successfully and restored normal ISO/raw USB images.
Previous regressions include PS/2, PIT, framebuffer/no-COM1, USB-only INTx/MSI/
MSI-X, UEFI/removable-media boot, two xHCI controllers, negative initialization
tests, shell typing, exact PMM recovery and zero unexpected handles/processes or
invariant failures. No new physical hardware test was performed.

## Files and stop boundary

Created: `kernel/arch/x86_64/ioapic.c`, `kernel/arch/x86_64/physical.c`,
`kernel/interrupts/ioapic_model.c`, `kernel/interrupts/phase6b1_test.c`,
`kernel/include/seyrix/ioapic.h`, `tests/Phase6B1.ps1`, `tests/phase6b1_state.py`,
`docs/apic.md`, `docs/ioapic.md`, and this report.

Updated ACPI parser/state/mapping, LAPIC/IRQ APIs and implementation, main's focused
build entry, Build.ps1, native fixtures, Phase6B wrapper and supporting docs.
Earlier uncommitted Phase5–6A work was preserved. No vendor/motherboard/PCI-ID
branch or quirk was added. No PCI ECAM enumeration, _PRT/AML, generic PCI INTx,
xHCI portability change, HID behavior, hub, mouse, storage or SMP was implemented.
Existing normal IRQs remain on PIC; only the controlled test uses IOAPIC.
