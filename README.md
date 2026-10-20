# Seyrix

Seyrix is an independent x86-64 operating system with a freestanding C17 kernel,
Limine boot handoff, and a Windows PowerShell build toolchain. It includes
preemptive single-CPU scheduling, isolated Ring 3 processes, native syscalls,
ELF64 applications, a read-only VFS, USB keyboard input, block storage, and
bounded experimental writable filesystems.

## Build and verify

See [build instructions](docs/build.md) and [verification procedures](docs/verification.md).
The standard build uses:

```powershell
.\scripts\Fetch-Limine.ps1
.\scripts\Validate-Tools.ps1
.\scripts\Build.ps1
.\scripts\New-Image.ps1
.\scripts\Run-Qemu.ps1
```

## Technical documentation

- [Architecture](docs/architecture.md), [memory](docs/memory.md), [scheduler](docs/scheduler.md), [processes](docs/processes.md), [syscalls](docs/syscalls.md)
- [Storage overview](docs/storage.md), [block devices](docs/block.md), [VFS](docs/vfs.md), and [filesystem designs](docs/phase8a-filesystem-design.md), [v2](docs/phase8b-filesystem-design.md), [v3](docs/phase8c-filesystem-design.md)
- [Hardware compatibility](docs/hardware-compatibility.md), [PCI](docs/pci.md), [USB](docs/usb.md), [xHCI](docs/xhci.md)
- [Console](docs/console-architecture.md), [keyboard](docs/keyboard.md), [native graphics API](docs/native-graphics-api.md), [native IPC API](docs/native-ipc-api.md)

## Development status

Phase 8B.5 is the latest completed phase in this checkout. Its software
acceptance covers read-only USB storage inventory and fail-closed identity
handling. Target-specific physical inspection remains pending independent device
identity evidence and review. Phase 8H security work remains pending. See the
[roadmap](docs/roadmap.md), [current engineering report](docs/latest-2026-10-20-phase8b5.md),
and [physical preflight procedure](docs/phase8b5-physical-usb-preflight-procedure.md).
