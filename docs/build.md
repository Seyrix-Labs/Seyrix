# Windows-native build

Requires Windows PowerShell 5.1 or PowerShell 7, LLVM Clang and `ld.lld`, Git,
Windows xorriso, and QEMU for x86-64. No GCC, NASM, CMake, WSL, or Visual Studio
runtime is linked into the kernel. Install native Windows tools from their
upstream distributions; xorriso builds may require accompanying runtime DLLs.
Tool installation is separate from the repository.

Put executables on PATH or set full executable paths in `CALYX_CLANG`, `CALYX_LLD`,
`CALYX_GIT`, `CALYX_XORRISO`, `CALYX_QEMU`. QEMU also checks
`C:\Program Files\qemu\qemu-system-x86_64.exe`. Paths with spaces are supported.
Validation is stage-specific: `Validate-Tools.ps1 -Stage Kernel` permits compilation
without image or emulator tools. The default checks all stages.

Run these from the repository root:

```powershell
.\scripts\Fetch-Limine.ps1
.\scripts\Validate-Tools.ps1
.\scripts\Configure.ps1
.\scripts\Build.ps1
.\tests\Inspect-Elf.ps1
.\scripts\New-Image.ps1
.\tests\Smoke.ps1
.\scripts\Run-Qemu.ps1
.\scripts\Clean.ps1
```

Configure records detected compiler/linker paths under `build/`; Build configures
automatically and recompiles every source. Clang targets
`x86_64-unknown-none-elf`, uses C17, freestanding compilation, kernel code model,
no red zone, no stack protector, no PIC/PIE, general registers only, and no unwind
tables. LLD links a static ELF with no undefined symbols and no runtime libraries.
Warnings are errors. Assembly uses Clang's integrated assembler and GNU syntax.

New-Image stages the kernel and pinned Limine assets into a BIOS/EFI El Torito
ISO. It uses relative xorriso paths for compatibility with native and Cygwin
Windows builds. This CD image requires no `limine bios-install` hard-disk step.
Do not write it to a physical disk as part of Phase 0 testing.

Run-Qemu uses software emulation (TCG), q35, 128 MiB, one CPU, BIOS, serial stdout,
and no monitor or graphical display. Ctrl+C stops it. Smoke starts a hidden QEMU,
captures fresh serial output, checks all boot lines in order, rejects panic, and
checks QEMU CPU registers through a localhost QMP monitor for `HLT=1` and cleared
interrupt-enable flag. It stops its own emulator process on success or failure.
Timeout is configurable:
`.\tests\Smoke.ps1 -TimeoutSeconds 30`. Logs remain under `build/`.

Panic-path verification:

```powershell
.\scripts\Build.ps1 -PanicTest
.\scripts\New-Image.ps1
.\tests\Smoke.ps1 -PanicTest
# Restore normal deliverable:
.\scripts\Build.ps1
.\scripts\New-Image.ps1
.\tests\Smoke.ps1
```

The panic option is a build-time test hook, not a runtime feature. Clean removes
only the workspace `build/` directory and rejects links; it keeps tool downloads.
Fetch-Limine downloads only a pinned bootloader checkout, verifies its commit and
unmodified tracked files, and never overwrites an existing checkout.

If local execution policy blocks scripts, use a session-scoped policy appropriate
to your machine, e.g. `Set-ExecutionPolicy -Scope Process Bypass`; scripts never
change global policy themselves.
