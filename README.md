# Seyrix

Seyrix is an independent x86-64 operating system with a freestanding C17 kernel,
Clang x86-64 assembly, Limine boot handoff and a Windows-native PowerShell toolchain.
Phases 0–5C provide protected memory, guarded stacks, interrupts, preemptive
scheduling, isolated Ring 3 processes, native syscalls, safe user-copy, static
ELF64 loading and a read-only SXR1 initramfs VFS.

Phase 5C adds a framebuffer TTY, IRQ-driven PS/2 keyboard, native stdio, minimal
libc/CRT and a real userspace shell. Normal boot reaches `$ `.

Phase 6A adds segment-zero PCI discovery, xHCI INTx events and USB HID Boot
keyboards feeding that same TTY. Physical USB keyboard acceptance was confirmed by the project owner; see
[Phase 6A report](docs/phase6a-report.md) for measured results and limitations.

## Build and run

Phase6B platform foundations through 6B.4 are delivered. Phase6B.1 provides real-boot validated ACPI discovery,
BSP LAPIC/IOAPIC foundations and shared dynamic vectors. See the
[focused report](docs/phase6b1-report.md) and [Phase6B status](docs/phase6b-report.md).
`tests/Phase6B1.ps1` checks live firmware and controlled IOAPIC delivery;
`tests/Phase6B.ps1` also runs the full Phase0–6A chain. Phase6B.2 adds ECAM and generic PCI MSI/MSI-X services; see [its report](docs/phase6b2-report.md) and `tests/Phase6B2.ps1`. Phase6B.3 implements bounded ACPI PCI INTx firmware routing and shared IOAPIC fallback; see [its report](docs/phase6b3-report.md) and `tests/Phase6B3.ps1`. Phase6B.4 adds protocol-aware xHCI ports, bounded USB2 hubs, nested keyboard routes, composite interface selection and basic hotplug. See [its report](docs/phase6b4-report.md), [hub limits](docs/usb-hubs.md) and `tests/Phase6B4.ps1`. USB mouse remains deferred until desktop/windowing. Pinned Limine cannot enter
Seyrix with UEFI and 64 MiB; the tests report that limitation separately.

```powershell
.\scripts\Fetch-Limine.ps1
.\scripts\Validate-Tools.ps1
.\scripts\Build.ps1
.\tests\Inspect-Elf.ps1
.\tests\Inspect-Initramfs.ps1
.\scripts\New-Image.ps1
.\scripts\Run-Qemu.ps1
```

Boot build/seyrix.iso in QEMU with a display and legacy keyboard. Commands:
help, clear, echo, pwd, ls, cat, info, exit. Bare executable names resolve under
/bin; try hello and filetest. No arguments are passed to spawned programs.

Outputs: seyrix-kernel.elf, libseyrix.o, hello.elf, filetest.elf, sh.elf,
initramfs.sxr and seyrix.iso. The reusable library is a relocatable ELF equivalent
to a static archive. Every CRT/library/application source rebuilds each time;
failed builds invalidate deliverables.

## Verify

```powershell
.\tests\Phase5C.ps1
.\tests\Phase6A.ps1
```

This runs the entire Phase0–5B regression chain, the real keyboard-driven
interactive 64/128/256 MiB matrix, native negative tests, framebuffer checks and
COM1-absent output verification, then restores the interactive image.
Build.ps1 -Regression selects the preserved self-test boot. Older Phase1–5B
scripts explicitly request that mode; their assertions remain intact.
Phase6A runs that complete chain, USB fault tests, then USB-only QEMU shell
sessions with `q35,i8042=off`, `qemu-xhci` and `usb-kbd`, including UEFI boot.
The PS/2 controller is absent from the USB-only VM. Normal image restoration
is preserved. See [PCI](docs/pci.md), [USB](docs/usb.md), [xHCI](docs/xhci.md) and
[HID keyboard](docs/hid-keyboard.md).

See [verification](docs/verification.md), [Phase 5C report](docs/phase5c-report.md),
[TTY](docs/tty.md), [keyboard](docs/keyboard.md), [libc](docs/libc.md),
[shell](docs/shell.md), [syscalls](docs/syscalls.md), [processes](docs/processes.md),
[VFS](docs/vfs.md), [ELF](docs/userspace-elf.md), [build](docs/build.md) and
[architecture](docs/architecture.md).

## Layout and limits

Phase 7A adds generic read-only block devices, interrupt-driven NVMe reads,
validated GPT discovery and partition child devices. The initramfs remains the
userspace root. Run `tests/Phase7A.ps1` for the full Phase0–6B.4 regression chain
and storage matrix, or `-RuntimeOnly` for focused storage verification.
See [storage](docs/storage.md), [block devices](docs/block.md),
[NVMe](docs/nvme.md), [GPT](docs/gpt.md) and [Phase7A report](docs/phase7a-report.md).
Filesystem writes and desktop work remain deferred.

Phase 7B adds explicit read-only FAT32 mounting through the existing VFS and
native file descriptors. Use `storage`, `mount nvme0n1p1 /`, `ls /`,
`cat /hello.txt`, `stat /hello.txt`, `checksum /tests/large.bin`, and `umount`.
Mounted disk paths replace `/`; boot files remain at `/initramfs/...`.
Only matching 512/4096-byte sector formats and ASCII 8.3 names are supported;
LFN entries are ignored and valid short aliases remain accessible.
Run `tests/Phase7B.ps1` for the host corruption tests, NVMe shell matrix and
Phase7A runtime/storage regressions. `-FullRegression` includes the historical
Phase0–6B.4 chain. See [Phase7B engineering report](docs/phase7b-report.md).

Phase 7C.1 adds read-only PCI AHCI/SATA disks to the same block/GPT/VFS stack,
with `sata0`, `sata1`, etc., IRQ completion, DMA bounce buffers and safe DMA
quarantine on uncertain teardown. `storage` reports NVMe and SATA; `storage
readtest` checks production reads and repeated-read consistency on each root
disk. Run `tests/Phase7C1.ps1` for AHCI host/QEMU validation and the Phase7A/7B
regressions. See [AHCI report and physical acceptance](docs/phase7c1-ahci-report.md).
The initramfs also carries `/bin/fatfiletest`, a native FAT32 descriptor probe
run as `/initramfs/bin/fatfiletest` while the test disk is mounted.
Physical FAT32 validation has not been performed.

kernel/ contains arch/x86_64, core, memory, interrupts, scheduler, process,
syscall, fs and drivers. userland/libc and userland/crt contain native library and
startup code; userland/apps contains independent ELF apps and diagnostic probes.
scripts/ and tests/ use Windows PowerShell 5.1-compatible APIs.

The system has one TTY, fixed queues/slots, a US legacy keyboard layout, a
read-only filesystem and a bounded foreground shell. It has no writable storage,
USB mouse, UAS, allocator in libc, fork, exec replacement, signals, pipes, networking,
dynamic linking, multiple consoles, GUI or SMP. No POSIX compatibility is claimed.
**Phase 6B.4 is scoped to xHCI portability, bounded USB2 hubs and keyboard reachability. USB mouse remains deferred until desktop/windowing; broader Phase 6 subsystems remain deferred.**
