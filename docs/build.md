# Windows-native build

Requires Windows PowerShell 5.1 or PowerShell 7, LLVM Clang and `ld.lld`, Git,
Windows xorriso, and QEMU for x86-64. No GCC, NASM, CMake, WSL, or Visual Studio
runtime is linked into the kernel. Install native Windows tools from their
upstream distributions; xorriso builds may require accompanying runtime DLLs.
Tool installation is separate from the repository.

Put executables on PATH or set full executable paths in `SEYRIX_CLANG`, `SEYRIX_LLD`,
`SEYRIX_GIT`, `SEYRIX_XORRISO`, `SEYRIX_QEMU`. QEMU also checks
`C:\Program Files\qemu\qemu-system-x86_64.exe`. Paths with spaces are supported.
Validation is stage-specific: `Validate-Tools.ps1 -Stage Kernel` permits compilation
without image or emulator tools. The default checks kernel, CD image, emulator
and USB generator dependencies. Optional UEFI firmware has its own `Uefi` stage
so missing firmware does not break the existing BIOS/CD workflow.

Run these from the repository root:

```powershell
.\scripts\Fetch-Limine.ps1
.\scripts\Validate-Tools.ps1
.\scripts\Configure.ps1
.\scripts\Build.ps1
.\tests\Inspect-Elf.ps1
.\scripts\New-Image.ps1
.\tests\Interactive.ps1
.\scripts\Run-Qemu.ps1
.\scripts\Clean.ps1
```

For the rolling production artifacts, use the convenience entry point:

```powershell
.\scripts\Build-Seyrix.ps1 -UpdateImage
.\scripts\Build-Seyrix.ps1 -Verify
.\scripts\Build-Seyrix.ps1 -Clean
```

`-UpdateImage` builds the ordinary kernel/userspace, validates and atomically
publishes `build/seyrix.iso`, then creates a separately named,
transactionally replaced `build/seyrix-dev.img`. The ISO retains BIOS and UEFI
El Torito boot entries. `-Verify` preflights QEMU/UEFI tools, uses
regression-enabled compilation, then
runs the existing BIOS Smoke and UEFI USB QEMU boot checks. `-Clean` invokes
the existing dry-run cleanup review; it does not erase image files or
persistent data. With no switch, the command performs an ordinary build and
publishes both artifacts.

The `.img` reuses the existing 128 MiB GPT/FAT32 EFI System Partition layout
from the USB generator. The helper validates a complete temporary image before
atomic replacement, but this layout has no data partition and is recreated on
every update. It does not preserve user or application data, and file-level
incremental updates are unsupported. `build/seyrix-usb.img` remains the
separate direct-USB compatibility artifact. Neither image script opens a host
disk or accepts a device path. Phase 7/8 disposable test-image ownership and
target selection are unchanged.

For `seyrix-dev.img`, a sidecar manifest records the published image hash and
layout. Updates refuse to replace an image that does not match that manifest,
so manual edits to its FAT32 partition are detected and preserved for review.
The image and manifest are staged separately; a manifest publication failure
rolls the image back when a prior image exists. Inspect retained `.tmp`,
`.previous`, or `.failed` transaction artifacts before retrying a failed run.
ISO builds pin volume and file timestamps to 2000-01-01 and use a stable,
profile-specific GPT disk GUID, so identical inputs produce byte-identical ISO
files without giving the separate profiles the same disk identity.

## Aero native application workflow

Build the Aero-enabled canonical ISO, which contains the C compositor, Aero UI
C++ framework demo, and existing native C applications:

```powershell
.\scripts\Build-Phase9A.ps1
.\tests\Phase9EHost.ps1
.\tests\Phase9E.ps1 -HostOnly
.\tests\Phase9E.ps1
```

`Phase9E.ps1` runs prior Phase 9D host regressions and production Aero UI host
checks. Without `-HostOnly`, it rebuilds `build/seyrix.iso`, then runs BIOS
QEMU at 64/128/256 MiB and UEFI QEMU at 128 MiB with QMP interaction and
screenshots. It attaches no physical disks. Evidence is saved in
`build/verification/phase9e/`.

To build another native C++ Aero UI program, include `<aero/aero.hpp>` and use
the framework's per-application widget factory, then link the library and C
renderer through `Build-App.ps1 -AeroUi`:

```powershell
.\scripts\Build-App.ps1 -Source .\userland\apps\aero-ui-demo\main.cpp `
  -Output .\build\aero-ui-demo.elf -AeroUi
```

To interact with the desktop, run the canonical ISO in the existing configured
SDL/xHCI launcher and enter `aerocomp` at the Seyrix shell:

```powershell
.\scripts\Run-Aero.ps1
```

`Clean.ps1` is a dry run by default. It reports build-directory and volume free
space, then lists only reproducible build outputs and the exact ISO staging
directories it would remove. Add `-Apply` to receive a typed confirmation
prompt. `-Full` also includes direct build-root ELFs, maps, initramfs and host
tool outputs, plus generated images, ISOs, firmware variables, framebuffer
captures and compiler outputs in a fixed allowlist of historical verification
snapshots. It retains compact reports/logs, source/configuration, user images,
every path marked physical or hardware, and the existing `seyrix.iso` and
`seyrix-usb.img`. `Clean-Build.ps1` is a compatibility wrapper for the same safe
allowlist. For example:

```powershell
.\scripts\Clean.ps1 -Full       # review only
.\scripts\Clean.ps1 -Full -Apply
```

ISO staging is removed automatically after successful ISO creation. Failed ISO
creation keeps the staging tree for diagnosis; rerunning `New-Image.ps1` first
replaces only its verified `build/iso-root` staging directory.

Phase 8C, 8D, 8E and 8F record compact inventories of earlier verification
evidence by default instead of recursively duplicating it into each new run.
Pass `-SnapshotPriorEvidence` when a self-contained copy is specifically
required. Phase 8G keeps temporary restore copies only during host regressions
and removes generated disk/capture outputs afterward, retaining compact logs and
JSON results. Phase 8G retains backup copies if restoration fails. Existing
historical snapshots are left untouched automatically.

Configure records detected compiler/linker paths under `build/`; Build configures
automatically and recompiles every source. Clang targets
`x86_64-unknown-none-elf`, uses C17, freestanding compilation, kernel code model,
no red zone, no stack protector, no PIC/PIE, general registers only, and no unwind
tables. LLD links a static ELF with no undefined symbols and no runtime libraries.
Warnings are errors. Assembly uses Clang's integrated assembler and GNU syntax.

New-Image stages the kernel and pinned Limine assets into a BIOS/EFI El Torito
ISO. It uses relative xorriso paths for compatibility with native and Cygwin
Windows builds. This CD image requires no `limine bios-install` hard-disk step.
Do not write it to a physical disk as part of verification.

Run-Qemu uses software emulation (TCG), q35, 128 MiB, one CPU, BIOS, serial stdout,
a visible framebuffer display, and no monitor. Ctrl+C stops it. Smoke starts a hidden QEMU,
captures fresh serial output, checks all boot lines in order, rejects panic, and
checks QEMU CPU registers through a localhost QMP monitor for `HLT=1` and IF set
in normal idle (IF clear for panic/fault images). It stops its own emulator
process on success or failure. Phase 2 additionally checks timer diagnostics
and PIC masks.
It also checks CPL 0, TSS/IDT, owned CR3, CR0.WP and EFER.NXE for completed
Phase 1 boots. Build.ps1 -Regression is required for a standalone normal Smoke run. Timeout and RAM are configurable:
`.\tests\Smoke.ps1 -TimeoutSeconds 40 -MemoryMiB 256`. Logs remain under `build/`.

Panic-path verification:

```powershell
.\scripts\Build.ps1 -PanicTest
.\scripts\New-Image.ps1
.\tests\Smoke.ps1 -PanicTest
# Restore normal deliverable:
.\scripts\Build.ps1
.\scripts\New-Image.ps1
.\tests\Interactive.ps1
```

The panic option is a build-time test hook, not a runtime feature. Clean uses the allowlist described above and rejects links; it keeps tool downloads.
Fetch-Limine downloads only a pinned bootloader checkout, verifies its commit and
unmodified tracked files, and never overwrites an existing checkout.

Full verification (close interactive QEMU instances holding the ISO):

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Phase5C.ps1
```

This cleans, builds, inspects ELF, creates ISO, boots at 64/128/256 MiB, runs
fault/memory and Phase 0 regression tests, then restores a tested normal image.
Evidence is preserved under `build/verification/`. Individual build modes:
`Normal`, `Divide`, `InvalidOpcode`, `PageFault`, `Guard`, `StackOverflow`,
`WriteProtect`, `NoExecute`, `MissingResponse`, `MalformedResponse`, `Memory`,
`Timer`, `Unrouted`. Phase2 includes the full Phase1 suite, a further 3000 timer
interrupts (approximately 30 seconds), unrouted-vector rejection and a restored
normal image at all three RAM sizes.

```powershell
.\scripts\Build.ps1 -Test PageFault
.\scripts\New-Image.ps1
.\tests\Smoke.ps1 -Test PageFault
# Restore normal after an individual test:
.\scripts\Build.ps1
.\scripts\New-Image.ps1
.\tests\Interactive.ps1
```

Regression boot includes PMM/VMM/IRQ/timer sanity checks; normal boot reaches the shell. `Memory` also tests exhaustion,
usable-only allocation, OOM and full recovery. Missing/malformed response tests
inject local memory-response substitutions without modifying Limine.

If local execution policy blocks scripts, use a session-scoped policy appropriate
to your machine, e.g. `Set-ExecutionPolicy -Scope Process Bypass`; scripts never
change global policy themselves.

## Physical USB image (UEFI)

The two targets serve different purposes:

| Artifact | Purpose |
| --- | --- |
| `build/seyrix.iso` | Existing BIOS/EFI El Torito CD image, including QEMU/CD regression tests. Do not assume it is a USB disk image. |
| `build/seyrix-usb.img` | 128 MiB raw GPT disk image with a FAT32 EFI System Partition, intended for direct USB imaging and x86-64 UEFI boot. |

Build and inspect the USB target separately:

```powershell
.\scripts\Build.ps1
.\scripts\Validate-Tools.ps1 -Stage UsbImage
.\scripts\New-UsbImage.ps1
.\tests\Inspect-UsbImage.ps1 -NegativeControls
.\scripts\Validate-Tools.ps1 -Stage Uefi
.\tests\UsbBoot.ps1
```

`New-UsbImage.ps1` uses PowerShell's built-in `Add-Type` and .NET to compile the
host-only `scripts/UsbImage.cs` helper. No partitioning/formatting tool, mount,
administrator privileges, WSL, Docker or new kernel dependency is needed.
It accepts no disk/device destination: it creates only the fixed regular file
`build/seyrix-usb.img`, rejects linked output paths, and validates the artifact
after reopening it. Identical inputs produce identical bytes (fixed GPT IDs,
volume serial, timestamps, allocation order and zeroed unused space).

The image has 512-byte sectors, protective MBR, primary/backup GPT with CRC32,
and one ESP of type `C12A7328-F81F-11D2-BA4B-00A0C93EC93B`, starting at LBA
2048 (1 MiB) and ending at LBA 262110. The FAT32 volume uses 512-byte clusters,
32 reserved sectors, two 2048-sector FATs, FSInfo and backup boot sectors.
Its contents are:

```text
EFI/BOOT/BOOTX64.EFI     pinned Limine x86-64 EFI application
boot/seyrix-kernel.elf  current built kernel, including the framebuffer message
limine.conf            byte-for-byte copy of tools/limine.conf
```

Firmware discovers `/EFI/BOOT/BOOTX64.EFI` through the standard removable-media
path; no manually registered NVRAM entry is required. Pinned Limine v10.8.5
finds `/limine.conf` on the boot partition; its existing
`path: boot():/boot/seyrix-kernel.elf` selects the ELF on that same partition.
The generator validates the pinned checkout using the existing commit check
and does not download or replace Limine. This target is UEFI-only; it does not
install a legacy/CSM hard-disk loader.

Write `seyrix-usb.img` **as a raw disk image, sector for sector, to the intended
removable USB flash drive** using your imaging tool. Copying the `.img` file onto
an existing filesystem does not create bootable media. Imaging replaces the
selected USB's partition table and contents: select the removable USB carefully,
never an internal system drive. These build/test scripts never write physical
devices. Select the USB's UEFI boot option on the test machine. Secure Boot trust
for this loader is not configured by this project; the verified firmware test
uses Secure Boot disabled.

`UsbBoot.ps1` uses Windows QEMU's `share/edk2-x86_64-code.fd` with its matching
`share/edk2-i386-vars.fd` template (the template's filename is also used for
x86-64 by QEMU's firmware descriptor). For another installation, set
`SEYRIX_UEFI_CODE` and `SEYRIX_UEFI_VARS` to a matching x86-64 EDK2/OVMF pair.
Missing firmware is an explicit failure, never a fallback to SeaBIOS.
Each run copies fresh variables into `build/uefi-test-vars.fd`, attaches the
raw image via an emulated xHCI USB mass-storage device, and attaches no CD-ROM.
The backing drive uses `format=raw,snapshot=on`, allowing guest writes in a
temporary overlay while preserving the deliverable. Read-only backing media
stalled the installed firmware/loader handoff during diagnosis; snapshot mode
booted the same image normally.

The test requires all existing normal Phase 0–4 serial, register, permission,
timer, scheduler and Ring 3 checks plus successful framebuffer output. Evidence
is saved as `build/verification/usb-uefi-*`, including the exact QEMU command
and a PPM screen capture. `tests/Phase4.ps1` continues to run the complete
existing BIOS/CD regression suite. Run it before rebuilding and verifying the
USB image for final delivery. UEFI/QEMU success does not establish physical
Lenovo hardware success. Phase 5 and kernel filesystem/storage support are not
part of this target.

## Build modes and Phase 5C artifacts

Default Build.ps1 builds the interactive kernel. -Regression retains the complete
Phase0–5B self-test boot; fault/panic selections also enable regression mode.
All regression entry scripts request this mode explicitly, preserving their
assertions and halt/CPU checks. Expected native outputs include libseyrix.o,
hello.elf, filetest.elf, sh.elf, abihello.elf, initramfs.sxr and seyrix.iso.
The library is a relocatable ELF aggregation because the pinned existing native
LLVM tool bundle supplies Clang/LLD but no llvm-ar. No extra tool was installed.
