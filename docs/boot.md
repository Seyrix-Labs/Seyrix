# Boot architecture

Implemented path: BIOS -> pinned Limine v10.0.0 CD loader -> higher-half ELF64 ->
`calyx_entry` (C) -> COM1 setup -> base revision check -> `kernel_main` ->
GDT/TSS/IDT -> validated/copied memory information -> PMM -> owned paging ->
guarded stack continuation -> memory sanity tests -> interrupt-disabled halt.

Limine supplies long mode, zeroed ELF BSS, initial mappings and stack. The C entry,
higher-half address, four ELF LOAD segments, strict build flags and loader pin
preserve the Phase 0 design. Requests remain linker-retained, base revision 3.
Unsupported paging modes or missing mandatory responses panic.

Entry disables maskable interrupts. COM1 stays polled, 115200 baud/8N1, with
bounded waits and loopback checking. Panic is best effort if serial fails.
No alternative diagnostic channel or framebuffer renderer exists.

Exceptions print name/vector, normalized error code, RIP/CS/RFLAGS/RSP/SS and
all GPRs; page faults also print CR2. Long-mode interrupt frames always contain
SS:RSP, including same-privilege entry. DF/NMI/machine check use separate ISTs.
All handlers halt; there is no recovery, IRQ routing, PIC/APIC setup or AP startup.

Normal completion, panic and exceptions use the existing Assembly `cli; hlt`
loop. This halts only the boot CPU. Loader memory remains reserved after the
stack/table switch. BIOS/QEMU is verified; UEFI and hardware are UNTESTED.
