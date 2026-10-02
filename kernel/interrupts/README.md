# Exceptions

`exceptions.c` prints normalized CPU frames to COM1 and halts. IDT/TSS layouts
and entry stubs live under `../arch/x86_64`. All CPU exception vectors are
installed; double fault, NMI and machine check use independent ISTs. Other IDT
vectors report unexpected interrupts. No maskable hardware IRQs are enabled.
