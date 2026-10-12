# Phase 8H subsystem invariants and dependency boundaries

This is preparation for the blocked audit, not a production-code security
review. The contracts below are derived from existing design documents,
published headers, and test entry points. They remain requirements to verify.
Historical documents describe their original phase; later phase documents take
precedence when planning current coverage. In particular, `boundary.md`, parts
of `interrupts.md`, `scheduler.md`, and `vfs.md` predate current capabilities.

## Ownership and dependency map

| Subsystem and source boundary | Required invariant | Dependencies and lifetime boundary |
|---|---|---|
| Boot, descriptors, interrupt assembly (`kernel/arch/x86_64`, `kernel/interrupts`) | GDT/TSS/IDT, kernel stacks, mappings and IRQ ownership exist before interrupt delivery. Entry preserves the architectural frame; return uses trusted stack and privilege state. | Limine supplies boot metadata. Scheduler changes CR3 and TSS.RSP0 together. DF/NMI/MC use dedicated IST stacks; ordinary interrupts use thread kernel stacks. |
| SYSCALL/SYSRET/IRET (`arch/x86_64/syscall.*`, `syscall/`) | User RSP is never a trusted kernel stack. Saved return state and user bounds are validated. Kernel GS and TSS.RSP0 correspond to the current thread. IF restoration preserves caller state. | ABI argument registers are RDI/RSI/RDX/R10/R8/R9; RCX/R11 are clobbered. Native ABI is version 1. No TLS or FP/SIMD context guarantee. |
| Physical allocation (`memory/pmm.c`) | Allocated frames have one explicit owner; failure and teardown return each owned frame exactly once. Allocation is serialized on the boot CPU. | VMM owns page-table frames, processes own user backing frames, scheduler owns kernel-stack frames, DMA owns device buffers. These categories must not free each other's resources. |
| Virtual memory and usercopy (`arch/x86_64/paging.c`, `memory/usercopy.c`, `process/regions.c`) | Private lower-half tables; shared supervisor-only upper-half tables; W^X and NX; full-span validation before copy-out. Allocation publishes only valid mappings and rolls back partial failure. | User range `[0x400000,0x80000000)`. Stack arena `[0x70000000,0x70080000)` is reserved. Active leaf changes require translation invalidation before frame reuse. |
| Process regions and stacks | At most 1024 user frames, 32 regions, eight user threads per process; exact-region protect/unmap; fresh pages zero-filled. | One-page user stacks have guards; scheduled kernel stacks are 64 KiB. Process I/O references exclude region mutation and delay teardown. No demand paging or automatic stack growth. |
| Scheduler (`scheduler/scheduler.c`) | One RUNNING thread; READY publication follows stack initialization. Stale IDs cannot wake a reused slot. No active kernel stack is freed. | Ordinary quantum is four delivered PIT ticks. Switches happen at established safe points after interrupt acknowledgement, or explicit syscall blocking. IF-clear/locked paths must not introduce immediate switches. |
| Process lifecycle (`process/process.c`, `fs/io.c`) | Termination, thread retirement, deferred I/O unwind, descriptor closure, address-space destruction and slot reuse obey ownership order. | Worker requests may live on a blocked syscall stack. I/O pins keep that stack and process mappings alive until the worker and syscall unwind. Pending termination must prevent new child execution. |
| ELF and startup (`process/elf.c`, `process/startup.c`) | Only supported ELF64 ET_EXEC inputs; bounded headers/extents; page-disjoint LOAD segments; W^X; entry in file-backed executable bytes; exact rollback. | VFS reads may block. Maximum image 16 MiB, 128 program headers, 16 arguments and 1024 string bytes. No PIE, dynamic linking, TLS or relocations. Writable executable contents are not snapshotted. |
| IPC (`ipc/ipc.c`, explicit spawn path) | Private handle membership plus matching owner/token authorizes every operation. Move publication follows all fallible child setup. Failed receive copy preserves queued message. | 16 pairs, eight handles/process, eight messages/direction, 256 payload bytes, eight waiters/operation/side. Monotonic tokens fail closed at exhaustion. No global lookup or PID authorization. |
| IPC closure and cancellation | Wait registration and predicate checks are atomic under local IRQ exclusion; waking requires rechecking ownership and queue state. | Close discards messages addressed to the closed side; a surviving peer may drain queued incoming messages before PIPE. Process termination revokes IPC even while I/O delays memory teardown. No endpoint pointer may survive sleep. |
| VFS, descriptors, initramfs (`fs/`, `process/fd.c`) | Process descriptors own open instances; invalid handles cannot index outside tables. Failed copies do not advance offsets. Mount and vnode references survive blocking operations. | 32 process descriptor slots, 64 global open instances, bounded paths. Initramfs backing is permanent; FAT32 is read-only. Later mount/path semantics supersede the original Phase 5B permanent-root description. |
| Block, GPT and DMA (`drivers/block.c`, `drivers/gpt.c`, `memory/dma.c`) | Validate full LBA/count/length arithmetic; retain devices across yields; partition translation is checked at both levels. DMA cannot be freed while device access remains possible. | DMA quarantine persists until reset/reboot. Block callbacks receive kernel buffers, not user pointers. Device IDs are monotonic; raw device pointers expire at unregister. |
| AHCI, NVMe, USB mass storage, VirtIO | Submission/completion ownership is explicit. Offline devices and uncertain writes do not trigger blind retry. Teardown quiesces DMA or quarantines it. | Write acceptance and durable flush are distinct. Host models exercise callbacks and fake registers, not real device timing. No physical write acceptance is authorized in Phase 8H. |
| SXFS v3 (`snapshotfs_v3.c`, `sxfs_kernel.c`) | Publish checksummed immutable metadata through commit records; recovery selects a valid committed snapshot. Failed/uncertain mutation poisons further mutation. | Isolated exact 256 MiB VirtIO profile and exclusive block grant only. Ordinary builds exclude SXFS. Checksums are not cryptographic integrity. Mock crash cuts do not establish arbitrary physical power-loss safety. |
| PCI, ACPI, interrupt routing | Validate discovered topology/configuration before mapping or routing; do not guess firmware routes. Device interrupt modes and vector ownership precede unmasking. | Shared IRQ/vector lifetime and controller quiescence underpin xHCI and storage. Single BSP acceptance does not establish SMP or universal firmware compatibility. |
| xHCI, USB descriptors, HID | Bounded rings/descriptor parsing and matched completions; short ISR work; topology and allocation in workers. Disconnect retires or quarantines DMA before reuse. | Boot keyboard/mouse protocols only; fixed device pools and bounded hub topology. MSI-X/MSI/INTx are separate acceptance modes. No universal HID descriptor support. |
| Graphics and input (`drivers/graphics.c`, USB HID, framebuffer) | One lease owner; private surfaces; full validation/staging before pixel stores; ordered event boundaries; terminal restoration after exit/fault. | Four surfaces, 128×64 maximum, 32 KiB staging, 128 events. Overflow drops newest and reports resynchronization. Motion coalescing must preserve button/key/device boundaries. |
| Event wake and diagnostic timing | Event wake requests earlier scheduling while retaining safe switch points, round-robin order and minimum peer progress. Diagnostic clock selection must report fallback limits. | Phase 8F event wake differs from ordinary IPC wake. PIT loses masked intervals; calibrated TSC measures software stages only. Neither establishes physical mouse-to-screen latency. |
| Build and packaging (`scripts/`) | Freestanding C17/general registers/no red zone; no hosted runtime. Production packaging excludes isolated fixtures and writable filesystem code. | Build variants share fixed output paths. Baseline runners therefore run sequentially inside a new source copy, with a private build tree and copied pinned Limine dependency. |

## Documents used for planning

- [Processes](processes.md), [syscalls](syscalls.md), [scheduler](scheduler.md),
  [memory design](phase8d-design.md), [native ELF design](phase8e-design.md).
- [IPC design](phase8g-design.md), [graphics design](phase8f-design.md),
  [event wake and timing](phase8f-latency-optimization.md).
- [VFS](vfs.md), [block contract](block.md), [SXFS v3](phase8c-filesystem-design.md),
  [USB interrupt delivery](usb-interrupts.md).

These are traceable design inputs, not newly verified implementation guarantees.
The later audit must inspect the owning production code and link each conclusion
to targeted evidence. SMP and physical-hardware acceptance remain excluded.
