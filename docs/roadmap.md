# Development roadmap

## Current status — 2026-10-22

Phase 9G.2 is the latest implementation verified in this checkout. The isolated
VirtIO-GPU 2D profile passed BIOS and UEFI QEMU tests, and the protocol, Display
Core, GFX/USB, and production Aero host suites passed. This does not verify
physical GPU behavior or VBlank. Phase 9G.3 has not started. Earlier Phase 8B.5
physical target-specific storage inspection and Phase 8H security review remain
pending; no physical disk was accessed during Phase 9G.2.

See the [Phase 8B.5 physical USB preflight report](phase8b5-physical-usb-preflight-report.md)
for that phase's history. See [the current Phase 9G.2 report](latest-2026-10-22-phase9g2-virtio-gpu.md)
for current evidence, limitations, and next steps.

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
