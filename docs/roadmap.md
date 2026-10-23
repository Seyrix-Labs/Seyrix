# Development roadmap

## Current status — 2026-10-23

Phase 9G.5C is the latest verified phase. The production BIOS/QEMU TCG kernel
links the Phase 9G.2 VirtIO-GPU backend, but explicit activation fails closed
because the guest cannot authenticate same-run host ownership evidence. BIOS
boot with the GPU absent or present-but-disabled passes; production GPU
initialization and the next integration stage remain NO-GO. The isolated
VirtIO-GPU driver, PCI, DMA, Display Core, GFX/Aero, USB, storage, and process
lifecycle regressions passed their recorded suites. This does not verify
physical GPU behavior or VBlank. UEFI remains blocked pending separate firmware
and GOP provenance verification. No physical disk was accessed.

See the [Phase 8B.5 physical USB preflight report](phase8b5-physical-usb-preflight-report.md)
for that phase's history. See [the current Phase 9G.5C report](latest-2026-10-23-phase9g5c.md)
for evidence, limitations, and the next-step decision.

## Delivered capabilities

- Phases 0–5C: x86-64 kernel foundations, memory protection, interrupts,
  scheduling, Ring 3 processes, syscalls, ELF64 userspace, read-only VFS,
  framebuffer TTY, keyboard input, libc, and shell.
- Phases 6A–6B.4: USB keyboard support, ACPI/APIC and PCI interrupt foundations,
  bounded USB2 hubs, keyboard routing, and hotplug.
- Phases 7A–7C.3: NVMe, AHCI, USB BOT, and VirtIO block reads; GPT and read-only
  FAT32 integration.
- Phases 7D–7F: bounded writable block experiments, power management, and
  physical boot stabilization. Physical writable-storage acceptance remains
  separate and pending.
- Phases 8A–8C: bounded isolated-QEMU writable filesystem formats.
- Phases 8D–8G: bounded process memory, native applications, graphics/input,
  and IPC features with single-vCPU QEMU acceptance.
- Phase 8B.5: isolated USB storage inventory and read-only preflight; physical
  target-specific inspection is still pending.

## Deferred work

Phase 8H security audit is pending. Physical USB target reads require independently
verified identity data and separate review. Physical writes, production writable
mounts, general POSIX compatibility, SMP, networking, dynamic linking, and a full
desktop environment are not established by the acceptance described here.

These phases describe repository evidence, not delivery promises. Consult the
current report and the retained technical specifications before planning work.
