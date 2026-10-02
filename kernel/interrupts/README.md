# Exceptions and IRQs

`exceptions.c` prints normalized CPU frames to COM1 and halts. IDT/TSS layouts
and entry stubs live under `../arch/x86_64`. All CPU exception vectors are
installed; double fault, NMI and machine check use independent ISTs. Other IDT
vectors dispatch through `irq.c` and return via IRETQ. `irq.c` owns exclusive
registrations, masking and backend EOI; `irq_test.c` verifies ownership/lifetime
and interrupt-safe synchronization. PIC and PIT implementations live in
`../arch/x86_64`; see `../../docs/interrupts.md` for contracts and limitations.
