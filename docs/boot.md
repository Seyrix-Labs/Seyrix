# Boot architecture

Implemented path: PC BIOS -> Limine El Torito CD loader -> Calyx ELF64 ->
`calyx_entry` (C) -> COM1 setup -> base revision check -> `kernel_main` -> halt.

Limine establishes x86-64 long mode, page tables, zeroed ELF BSS, and a boot stack
following its protocol. The ELF entry is a C function using that ABI and stack;
Calyx does not pretend it has implemented firmware discovery or its own bootstrap
page tables. Requests are retained between start/end markers by the linker.
Only the base revision tag is needed for Phase 0.

Entry explicitly disables maskable interrupts. UART setup disables UART interrupts,
selects 115200 baud/8N1, clears FIFOs, and tests loopback. Polling output has a
bounded spin count to avoid permanent panic deadlock on a missing/broken UART.
If UART initialization fails, panic is best effort and may be silent. No other
diagnostic channel exists yet.

The normal path emits the three identifying lines and a completion line. Panic
emits `CALYX PANIC: <reason>`. Both ultimately enter Assembly `cli; hlt` in a loop.
The loop safely halts this boot CPU with maskable interrupts disabled. NMI/exception
handling and stopping other CPUs are not implemented. Do not run on hardware yet.

No GDT/IDT replacement, physical allocator, owned stack, framebuffer, boot-data
reclamation, or AP startup exists. Until later phases copy boot data and establish
owned mappings/stacks, bootloader memory must not be reclaimed.

Protocol reference: [Limine boot protocol](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md).
The vendored header comes from the pinned v10.0.0 binary checkout, not moving trunk.
