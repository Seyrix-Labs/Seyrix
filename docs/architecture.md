# Architecture and decisions

Status: Phases 0–5C boot, CPU/memory, scheduling, isolated processes, the native
syscall entry path, safe user-copy foundations, and a minimal ELF loader are
implemented alongside read-only VFS/initramfs and process-local descriptors.
Later work adds owned graphics, bounded IPC, and the first Ring 3 Aero
compositor; see [Aero compositor](aero-compositor.md).
See [verification procedures](verification.md) for available checks.
Phase6A adds PCI/xHCI/HID keyboard support; physical acceptance is tracked
separately; see [HID keyboard](hid-keyboard.md) and [hardware compatibility](hardware-compatibility.md).

Seyrix owns its kernel implementation. Limine supplies only the initial loader
and boot handoff; no existing kernel, hosted runtime, Windows API, Linux, Cosmos,
or WSL forms any part of the kernel. Development tools may be installed anywhere
on Windows; their install directory does not become a target dependency.

The planned design is a modular monolithic kernel. Memory management, scheduling,
syscalls, VFS, IPC, and core device drivers will execute in ring 0, with explicit
internal interfaces. This avoids introducing a distributed kernel protocol before
there is evidence that it is needed. Services, shell, desktop, applications, libc,
and compatibility layers will execute in protected user space.

`kernel/arch/x86_64` owns CPU instructions, boot protocol integration, link layout,
and early PC UART access. Core code uses `seyrix/arch.h` and cannot directly issue
port I/O. The serial interface is deliberately an early-boot interface, not a
general console framework. Hardware descriptor layouts, exception entry stubs
and page-table formats also live under `arch/x86_64`. `interrupts/exceptions.c`
owns serial fault reports; `memory/pmm.c` owns frame allocation; `core/main.c`
orders initialization through subsystem interfaces. No device registry exists.

The narrowly scoped USB path is PCI discovery → xHCI MMIO/DMA/events → USB
root-device enumeration → HID Boot keyboard → the existing generic keyboard
queue → TTY → Ring 3 shell. PCI configuration access stays behind `seyrix/pci.h`;
USB parsing and HID report translation do not depend on controller registers.
Fixed controller/device pools replace a general heap. DMA ownership and PIC
INTx constraints are documented in [xHCI](xhci.md). There is no mouse, storage
or general device/hotplug framework in this phase.

Decisions:

- C17 and ELF64 System V AMD64 calling convention, explicit cross target.
- Higher-half kernel linked at `0xffffffff80000000`; KASLR disabled for bring-up.
- Distinct page-aligned RX, R, and RW load segments; boot requests remain writable
  because Limine updates the revision tag. No W+X load segment.
- Clang integrated assembler for CPU helpers and exception stubs. Privileged
  instructions live under `arch/x86_64`; generic boot code contains explicit
  Assembly fault-injection test hooks only.
- Limine v10.0.0 binary commit pinned, base revision 3. Protocol and host binaries
  are third-party boot components, not kernel foundations.
- Direct PowerShell compilation with explicit sources and strict warnings.
- BIOS CD boot is the tested baseline. The ISO includes EFI boot assets; UEFI
  and hardware support require separate verification.
- Serial diagnostics remain mandatory. The existing physical framebuffer path
  and owned-paging presentation are retained. Phase 9A adds a small tiled
  software compositor in Ring 3; GPU acceleration and a general desktop
  environment remain deferred.
- Kernel selectors 0x08/0x10, Phase 4 IRET user selectors 0x1b/0x23, dedicated
  SYSRET user selectors 0x33/0x2b, and TSS selector 0x38. STAR selector ordering
  requires the SYSRET SS selector to precede CS by eight bytes.
  The IDT contains 256 present ring-0 interrupt gates.
- Stubs save 15 GPRs and the long-mode CPU frame, clear DF, align the C call
  stack and normalize error codes. CPU error-code vectors: 8, 10–14, 17, 21,
  29, 30. Other vectors receive synthetic zero. Exceptions halt; routed IRQs return.
- Double fault, NMI and machine check have separate guarded IST stacks.
  Maskable interrupts stay disabled until owned paging, IRQ routing and the PIT
  clock are ready. PIC is isolated behind a controller interface; IRQ dispatch
  owns callback lifetime and EOI. See `interrupts.md` for contracts and limitations.
- Owned four-level supervisor paging, 4 KiB leaves, NX required, CR0.WP enabled.
  See `memory.md` for ownership, reservations and stack layout.
- Native syscall entry uses SYSCALL/SYSRET with IRETQ fallback. `swapgs` is paired
  with a kernel-GS record containing only the current trusted stack top and saved
  user RSP; scheduler updates it with TSS.RSP0. Syscall execution keeps IF clear.
- Phase 5B supplies independent ELF files inside a validated root initramfs and supports only static ELF64
  ET_EXEC PT_LOAD images. User-copy consults page tables and checks each page.
  No SIMD state is enabled or saved; user builds use general registers only.

The version 1 native Seyrix syscall ABI is documented in `syscalls.md`. It makes
no Linux or POSIX compatibility claim. Later ABI changes require explicit
versioning before distributing native applications.

The root VFS owns a fixed pool of 64 open handles. Filesystem drivers own permanent
immutable nodes and implement lookup/read-at. Processes own 32 descriptor slots;
3–31 are usable and deferred reap closes them all. The ELF loader reads generic
VFS handles. See vfs.md and initramfs.md. Phase 5C has not started.

## Phase 5C console path

PS/2 IRQ1 -> bounded generic keyboard FIFO -> kernel input worker -> canonical
TTY -> fd 0 read -> native Ring 3 shell. fd 1/2 write -> bounded usercopy staging
-> TTY output -> existing framebuffer aperture/font renderer. Independent
serial diagnostics mirror output for automated observation. The shell uses
opendir/readdir for listing and spawn/wait for isolated ELF applications.

Normal boot initializes the scheduler, mounts initramfs, initializes TTY/input
and loads /bin/sh. Regression builds use Build.ps1 -Regression, retaining the
full Phase0–5B self-test path and original halt/screenshot behavior. No Phase6
storage, filesystem writes, networking, SMP or additional terminal machinery
is included.

## Phase6B firmware foundation

Optional ACPI discovery separates physical mapping from a bounded pure parser.
Validated MADT/MCFG snapshots feed the generic BSP LAPIC/IOAPIC foundation.
Firmware table views are temporary read-only mappings; parsed state has kernel
lifetime. MSI and IOAPIC routes share the IRQ subsystem's dynamic vector pool.
Normal PIC/PIT/PS2 behavior remains; controlled IOAPIC proof uses a focused image.
No PCI INTx/ECAM, USB hub or xHCI/HID expansion is included. See [ACPI](acpi.md),
[APIC](apic.md), [IOAPIC](ioapic.md) and the [firmware specifications](acpi.md) and [APIC specifications](apic.md).

Phase6B.2 introduces segment-aware PCI config access (validated MCFG ECAM with
segment-zero mechanism-1 fallback), bounded bridge/multifunction enumeration,
BAR mappings, defensive conventional capabilities and opaque PCI IRQ handles.
xHCI consumes PCI services and retains USB events/rings. See pci.md,
pci-ecam.md and pci-interrupts.md. Modern PCI INTx routing remains unimplemented.

## Phase 6B.3 PCI INTx routing

Boot discovers FADT-linked DSDT and root-linked SSDTs, checks and copies bounded
AML, and caches root bridges and PCI routing tables before unmapping firmware.
The evaluator is restricted to PCI routing values and a safe private `_PIC`
store; it has no hardware operation-region or link-programming facility.
PCI IRQ setup still tries MSI-X and MSI first, then resolves Interrupt Pin
through ACPI and bridge ancestry to IOAPIC. Drivers use the same generic handle.
Shared level GSIs have bounded claimed dispatch, one LAPIC EOI per sequence,
owner-specific gating and safe last-owner quarantine. PIC/PIT/PS2 remain intact.
See [AML subset](acpi-aml.md), [PCI routing](pci-routing.md) and
[PCI routing](pci-routing.md). No full AML interpreter, ACPI power
management, SMP, IOMMU, interrupt remapping or unrelated device subsystem is added.

## Phase 6B.4 USB topology

Each xHCI controller owns protocol-aware root records and eight reusable device
objects. Parent/port ownership, bounded route strings and inherited TT ancestry
link hubs to keyboard children. Command and EP0 operations are serialized in boot
or the single deferred USB worker. ISRs consume events and keyboard reports; a hub
bitmap remains disarmed until deferred port work clears it. A separate sleeping
kernel worker scans topology every 250ms, leaving the TTY keyboard worker independent.
PIT wakes that worker through `usb_topology_tick`; no hub request runs in timer/USB IRQ.
The worker stack and static DMA pools are included in PMM accounting. Confirmed
Disable Slot permits object reuse; uncertain retirement quarantines object and DMA.
USB mouse remains deferred until desktop/windowing; no unrelated Phase 6 subsystem
is introduced.

Phase 7A storage uses generic PCI discovery and interrupt allocation, NVMe admin
and one I/O queue pair per controller, a generic block registry and validated GPT
partition children. Reads sleep until interrupt completion or a timer timeout;
internal contiguous DMA bounce buffers avoid publishing caller page layouts.
DMA ownership remains with each controller until RDY clears and its IRQ handle
is released. Uncertain ownership quarantines memory. The dedicated storage boot
checks exact PMM recovery including retained architecture page tables. The normal
userspace root remains the read-only initramfs. See storage.md, block.md, nvme.md
and gpt.md; writes, AHCI and desktop work are outside this phase.
