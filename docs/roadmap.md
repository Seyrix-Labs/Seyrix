# Development roadmap

## Current status — 2026-10-20

Phase 8B.5 is the latest completed phase evidenced by this checkout. The
inventory-only USB storage preflight build and its documented software
regressions passed. QEMU did not expose a unique identifier for the intended
physical disk, so target-specific reads and physical hardware acceptance remain
pending. No physical writes were performed. Phase 8H remains pending because its
planned security scan was blocked before starting.

See [the current engineering report](latest-2026-10-20-phase8b5.md) for the
verified status, evidence, limitations, risks, and next steps.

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
