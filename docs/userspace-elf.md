# Native userspace ELF format

Seyrix loads the Phase 5A static ELF64 subset through
`kernel/process/elf.c` and the existing process/VMM ownership APIs. The hello
program is independently compiled from `userland/apps/hello/main.c`, linked by
`userland/linker.ld`, and stored in initramfs as `/bin/hello`. Its bytes are
not linked into kernel `.rodata`.

## Accepted format

- ELFCLASS64, little endian, current ELF version, ET_EXEC, EM_X86_64.
- PT_LOAD segments whose file and memory ranges are valid and wholly within the
  Seyrix userspace interval.
- Statically linked images with no PT_INTERP or dynamic dependencies.
- Read-only executable and writable NX segments; W+X is rejected.
- Nonoverlapping segment memory ranges and an entry point inside executable
  PT_LOAD memory.

The loader checks header/table extents, arithmetic overflow, `p_filesz <=
p_memsz`, mapping overlap, address bounds, and supported program-header types.
Every allocated frame is zeroed before file bytes are copied, which provides
clean BSS and page padding for aligned or unaligned segment boundaries. Failed
loads unmap and free every frame allocated by that load before returning false.
Process teardown later frees owned frames and page-table frames through existing
deferred reaping.

Unsupported formats include ELF32, other byte orders or machines, ET_DYN,
interpreters, relocations, shared libraries, dynamic linking, demand paging,
stack growth, and unsupported program headers. Distinct segments that need
different permissions in the same page are rejected rather than merged.

## Build and boot

Run `scripts/Build.ps1` from PowerShell. It uses the configured Clang/LLD with
`--target=x86_64-unknown-none-elf`, freestanding flags, no red zone, no PIC/PIE,
and `-mgeneral-regs-only` because Seyrix does not save SIMD state. The user
syscall wrappers are in `userland/lib/syscall.S`. The resulting independent
`build/hello.elf` and `build/filetest.elf` are packaged by
`scripts/New-Initramfs.ps1`; Limine supplies `/boot/initramfs.sxr`.

The kernel validates Limine module metadata, reserved memory range and the
complete archive before mounting `/`. Boot opens `/bin/hello` through VFS.
`elf_load_file` consumes the generic handle using offset reads, closes the boot
handle after loading, and shares all validation and mapping code with the
memory-based `elf_load` adapter used by Phase 5A negative fixtures. Neither
adapter creates a special hello path. Headers, program headers and segment
bytes are read through the same generic file interface. At most 128 program
headers and 128 owned pages are supported; a bounded 7 KiB header buffer fits
the guarded 64 KiB kernel stack. A read failure rolls back allocated frames.
The loader creates an ordinary isolated process, maps
the ELF through VMM, creates a guarded stack, enters Ring 3, and runs the app's
getpid, unknown-syscall, malformed-pointer, cross-page diagnostic, and exit
checks. The boot self-test repeats load/run/exit/reap 20 times and checks exact
PMM recovery each cycle.

The filetest ELF follows exactly the same load path and runs 20 additional
cycles. See `phase5b-report.md` for current measured acceptance and
`phase5a-report.md` for historical Phase 5A results. There is no public exec syscall.

## Phase 5C startup

hello, filetest and sh use userland/crt/start.S and the reusable libseyrix.o.
Startup aligns the guarded initial stack, invokes main(void), and exits with its
return code. Static ELF64 LOAD-only validation, separate RX/RW mappings, NX,
CR0.WP and usercopy remain. /bin/abihello retains the previous handwritten ABI
probe unchanged; kernel regression lifecycle tests use that executable.
