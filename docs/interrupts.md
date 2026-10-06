# Phase 2 interrupt and timer foundation

The boot CPU remains the only CPU. No threads, scheduler, userspace or SMP are
implemented. GDT/TSS/IDT, owned paging, WP/NX and guarded stacks precede IRQ setup.
Interrupt gates clear IF. Vectors 0–31 retain the fatal exception path; other
vectors use returning IRQ dispatch, restoring all 15 GPRs and the saved CPU frame
with IRETQ. An unrouted vector panics with IF clear. No IST is assigned to ordinary
IRQs; they use the guarded kernel stack. SIMD/FPU use remains prohibited.

## Controller and ownership

`irq_controller` separates line/vector routing, mask readback, spurious-entry
handling and end-of-interrupt from generic ownership/dispatch. The bootstrap
backend uses two 8259 PICs remapped to vectors 32–47. IRQ2 is reserved for cascade.
All lines start masked; enabling a slave line enables cascade, and masking the
last slave masks cascade. IRQ7/15 ISR checks follow spurious acknowledgement rules:
no EOI for spurious IRQ7, master EOI only for spurious IRQ15. Real slave IRQs receive
slave then master EOI. Unowned delivered IRQs are masked and acknowledged.

PIC is chosen because the current kernel has no ACPI parsing, MMIO cache policy,
APIC discovery or topology code. It reliably works in the existing q35 BIOS/TCG
fixture without adding those dependencies. APIC/IOAPIC should supply a new backend
with firmware-derived routing; generic drivers must never touch PIC ports. The
current immutable routing interface is a seam, not a complete SMP routing API.

Each line has one owner pointer, callback and context. Registration rejects null,
invalid, reserved and occupied resources, and starts masked. Only the matching
owner may change the mask or remove the registration. Removal masks before clearing
the callback. Owner/context storage remains alive until successful removal returns.
PIC masking does not drain a pending edge: a replacement owner can observe a
previously pending interrupt. Drivers must quiesce their device before removal.

Registration/mask/removal serialize under an IRQ-safe spinlock. Mutation during
dispatch is rejected. On the single CPU, successful removal guarantees no callback
is executing. SMP will require callback lifetime synchronization before this
guarantee can be extended to other CPUs. Callbacks must remain short, must not
enable IF, block, allocate, log routine ticks or call PMM/VMM. Exception/NMI paths
remain separate; these locks are not NMI-safe. There is no shared IRQ registration.

## Clock

PIT channel 0, mode 2, divisor 11932 at nominal 1193182 Hz provides approximately
100 Hz. This source needs neither calibrated busy loops nor APIC/HPET MMIO and is
suitable for the existing QEMU machine. The timer exclusively owns IRQ0/channel 0;
duplicate initialization/ownership fails. Shutdown with IF clear masks/removes
IRQ0 and stops periodic PIT operation. Restart preserves elapsed ticks.

`kernel_ticks()` snapshots delivered interrupts. `kernel_time_ns()` multiplies
ticks by the integer period derived from the actual divisor (10000150 ns), not
an assumed 10 ms. Both counters saturate rather than roll backward; nanoseconds
saturate after roughly 584 years. Integer truncation contributes less than 1 ns
per tick; oscillator accuracy is platform-dependent. This is monotonic elapsed
delivered-period time, not wall time or a precise measurement of host elapsed
time. Masked/long-disabled intervals can coalesce or lose ticks. A future scheduler
must not mistake this for deadline-grade accounting; APIC/HPET/TSC discovery and
calibration can improve the source while retaining the generic time API.

## Interrupt state and idle

`arch_irq_save()` snapshots flags and disables IF with a compiler memory barrier.
Restore changes only IF to the saved state. Nested critical sections release in
reverse order. A nonrecursive C17 atomic-flag spinlock disables local interrupts
before acquiring and restores the prior state after release. It supplies future
SMP acquire/release semantics but neither CPU startup nor SMP lifetime guarantees.

Boot verifies IF clear before controller setup and again after timer setup. Only
then does it enable interrupts. Idle uses adjacent `STI; HLT`, avoiding a lost
wakeup between enabling IF and sleeping. Timer delivery returns to idle with IF
restored by IRETQ. Panic and exceptions retain the existing `CLI; HLT` loop.
PMM/VMM remain IF=0 APIs; Phase 2 callbacks never access them.

## Verification fixtures

Small normal-boot tests follow the existing memory-test approach. Software INT33
tests stub return, callback invocation, owner rejection in callbacks and removal;
it is not claimed as physical IRQ1 delivery. Real IRQ0 repeated delivery proves
PIT routing and EOI. The normal image logs two timer snapshots once after 100
interrupts, never once per tick. The Timer image additionally waits for 3000 more
interrupts, approximately 30 seconds, using HLT.

A bounded PIT channel 2 one-shot polls for approximately 30 ms solely to test
IRQ0 masking with IF set. No ticks may arrive during that window; IRQ0 is then
unmasked and repeated delivery is required. Channel 2 is a boot-test resource
with no production driver; port 61 gate/speaker state is restored. The fixture
leaves channel 2 in one-shot mode. This polling is not the kernel timer source.
Future speaker support must remove or explicitly own this fixture resource.

`tests/Phase2.ps1` first runs the complete Phase 1 suite, then Timer and Unrouted
images, and finally rebuilds/retests the normal image at 64/128/256 MiB. Smoke
checks ordered serial messages, tick/time values, live IF/HLT, PIC IMRs, owned
CR3, WP/NX and old fault diagnostics. Fault tests still require IF clear.

## Phase 6A message interrupts

The historical Phase2 PIC contract remains for PIT/PS2. Phase6A adds a lazy
bootstrap LAPIC and separately owned message vectors 0x50..0x6f to the generic
layer. MSI/MSI-X delivery uses LAPIC EOI and never PIC EOI. The PIC continues via
BSP LINT0 ExtINT virtual wire; no IOAPIC routing or SMP framework was added.
See [USB interrupt delivery](usb-interrupts.md) for programming and lifecycle rules.
