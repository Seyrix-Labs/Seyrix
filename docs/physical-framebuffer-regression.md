# Physical framebuffer regression investigation — 2026-10-07

**Post-bootstrap localization:** the user physically passed frozen stages 5,7,9,11 with NVMe disabled. All intervals through Stage 11 are closed. The black-screen regression occurs afterward; use [normal-startup frozen checkpoints](physical-startup-framebuffer.md). No fix has been attempted.

**Latest physical evidence:** descriptor checkpoint 01 and 20 both PASS; descriptor initialization is physically viable and closed for this follow-up. The progressive Stage-11 black framebuffer does not localize a Stage-3→4 failure. Use [independently frozen stages 4–11](physical-frozen-framebuffer.md) and its coarse/intermediate test order. Earlier localization suggestions below are historical, not current instructions.

## Physical evidence and history boundary

The user confirmed `60b876cd70563d63058a8b9b4aeb594a7986295c` as the build that displayed the color diagnostic on this same machine. Current physical builds lose display even with NVMe initialization disabled. This rules out NVMe initialization as a necessary trigger. No new physical checkpoint observation is available yet; this investigation does not claim a physical fix.

There is exactly one descendant commit before HEAD: `ec9bc8e` (userspace, USB keyboard, PCI interrupts). Much of Phase 6B.3–7A is still uncommitted. Consequently a commit bisect has only two endpoints and cannot divide that large commit further. Both endpoints were rebuilt from isolated `git archive` snapshots with the same pinned Limine loader, and both produced structurally validated raw UEFI images. Neither rebuild has been classified by a new physical boot. QEMU is not a physical pass/fail oracle.

## Pre-storage change inventory

The saved `baseline-to-head.diff` is the complete committed kernel/build/userland delta; `head-to-instrumented-worktree.diff` records tracked working changes. Untracked source files are separately listed in the evidence manifest. The relevant execution changes are:

| Area | Baseline → HEAD / existing working changes | Earliest execution |
|---|---|---|
| Limine requests / kernel entry (`boot.c`, `boot.h`) | RSDP request; required revision-1 internal module request for `/boot/initramfs.sxr`; request-array growth; module globals. Normal entry still disables IRQs, initializes optional COM1, checks base revision 3, then invokes the same early framebuffer validator. | Loader processing happens **before entry**; added module validation happens after descriptor tables. |
| Descriptor tables (`descriptors.c`) | GDT grows 7→9 entries; TSS moves slots 5/6→7/8, selector 40→56; extra syscall data/code descriptors; user GDT checks; `arch_tss_init` now writes IA32_KERNEL_GS_BASE before LTR. | Between initial framebuffer paint and memory validation, before normal IDT initialization. |
| Module and RSDP validation (`boot.c`) | Module count/revision/size, pointer and reserved-memory checks; module data must be mapped and reserved; module fields are initially dereferenced before reserved-map validation. RSDP response is checked as loader metadata. Existing memory entry overlap/overflow/kernel-coverage rules are retained. | During `boot_memory_init`, before PMM. |
| Framebuffer (`framebuffer.c`, `framebuffer.h`) | Expanded font and console clear/put/scroll functions; no prior change to `framebuffer_early`, aperture ownership checks, layout arithmetic, capture, BAR-free pixel mapping, or CR3 ownership transfer. Earlier NVMe diagnostic work only suppresses later console clears when its switch is enabled. | Font/console changes are normally used after the first framebuffer write. |
| Paging (`paging.c`, `vmm.h`) | Page queries additionally return effective USER permission; a user-query helper was added. Working tree adds cumulative table allocation accounting. Initial allocation, HHDM traversal, framebuffer UC PAT-slot selection, PGE clear, CR3 switch and W^X verification otherwise retain baseline logic. | Query extension/accounting execute during bootstrap; user-address-space helpers execute later. |
| PMM (`pmm.c`, `pmm.h`) | Working tree adds contiguous allocation below a limit. PMM bitmap initialization and single-page allocation remain baseline logic. | New allocator is used by later DMA clients, not initial PMM setup. |
| Post-CR3 bootstrap (`main.c`, new firmware/PCI files) | ACPI discovery and PCI ECAM configuration now run before guarded-stack entry. Working tree adds bounded DSDT/SSDT AML routing, routing reset/cache and related temporary mappings. | After framebuffer ownership transfer, before interrupt-controller initialization. |
| Interrupt startup (`pic.c`, `irq.c`, new `lapic.c`, `ioapic.c`, `physical.c`, headers) | Normal PIC controller initialization is unchanged. Message-vector ownership/dispatch and LAPIC/IOAPIC backends were added, but their hardware initialization is requested by later PCI clients or focused test modes. PIT working changes tick USB topology and NVMe; both are inert before their controllers exist. | After guarded-stack entry. |
| Main continuation | Self-tests now gated by regression builds; timer initialization retained for normal boot. Syscall MSRs, scheduler, initramfs mount, TTY clear, PS/2 and USB startup now precede shell output. Storage code begins after this probe's final stop. | Later than initial framebuffer writes; TTY clear can erase an earlier successful display. |
| Build and image packaging | Build adds firmware/PCI/userspace/USB and later storage objects, separate user ELF builds, libc, SXR1 initramfs creation. ISO/raw FAT image adds `/boot/initramfs.sxr`; FAT creator/validator accepts/checks this fourth file. Required module loading changes the bootloader's memory allocations and kernel placement. | Before entry, plus indirect kernel/loader layout effects. |
| Unchanged inputs | Kernel linker script, `tools/limine.conf`, pinned Limine commit, compiler target/kernel flags, base revision, framebuffer request revision, framebuffer layout header, UART/log best-effort behavior, CPU entry/stack assembly, exception stub assembly and exception-dispatch implementation were unchanged by the committed delta. Working `string.c` adds memmove but preserves existing helpers. | No new instruction-level mechanism here; addresses/layout still change. |

Rebuilt baseline has 215,894 bytes across PT_LOAD memory sizes; rebuilt HEAD has 404,008 bytes. The instrumented current tree is substantially larger again (see `elf-layout.json`). Entry shifts from `0xffffffff80001640` to `0xffffffff80001700`. Segment flags remain separated RW/RX/R. Thus unchanged page-table code is not proof of unchanged physical allocations or loader state.

## Diagnostic changes made in this investigation

`Build.ps1 -EarlyFramebufferDiagnostic -BootCheckpoint N` enables the probe; default N is 11. `N=0` continues through the normal boot path; N=1…11 halts at that milestone. Default builds compile inert hooks. Phase 7A functions and storage source files were not changed.

The implementation changes are confined to `boot.c` (earlier entry hook), `framebuffer.c`/`framebuffer.h` (probe state, fills and safe failure output), `main.c` (milestone calls), `paging.c` (prepare/switch hooks), `descriptors.c`/`cpu.h` (diagnostic IDT), `panic.c` and `exceptions.c` (failure hooks), and `Build.ps1` (opt-in flags). New tests are `EarlyFramebuffer.ps1` and `early_framebuffer.py`.

Entry calls the probe **before UART setup or normal kernel initialization**. It validates the response, bounded descriptor list, scalar descriptor layout, inherited writable translation of every framebuffer page, and memory-map aperture ownership. It then performs direct volatile stores using the Limine pointer, pitch, bpp and RGB masks. It never allocates memory, modifies PAT, needs a timer, assumes identity mapping, or dereferences EDID/mode lists. The first three paints are solid fills; later paints include an eleven-cell stage strip at 1/8 screen height. A fixed finite PAUSE loop gives intermediate colors a visibility window; freeze images give a stable physical observation.

Entry cannot safely paint before a framebuffer is validated. Stages 1 and 2 are latched/acknowledged once access is safe; stage 3 confirms the first complete fill. A blank screen can still mean loader failure, entry/stack failure, rejected/unsupported framebuffer, or a fault in the inherited page-table walk before an owned IDT exists. It cannot honestly be assigned to CR3 from the present physical evidence.

A diagnostic-only IDT with IST=0 is installed after owned GDT setup and before the new TSS WRMSR/LTR steps; the ordinary IDT subsequently replaces it. This lets that early TSS/MSR exception path reach the existing exception dispatcher without depending on a prepared TSS. It cannot guarantee recovery from a fault during GDT switching or from an unusable boot stack.

Before CR3, the complete replacement framebuffer mapping is checked for correct physical pages, writable/NX/supervisor permissions. Failure access is suppressed across the CR3 switch. Immediately afterward, active translations are validated before any store, then stages 8 and 9 are painted. If post-CR3 validation fails, the probe deliberately avoids a speculative store; the previous stage-7 image may remain visible. Active mappings are rechecked before panic/exception output with recursion suppressed.

| Stage | Color RGB | Meaning |
|---|---|---|
| 1 | dark red (80,0,0) | Kernel entry acknowledged once framebuffer access is safe. |
| 2 | orange (255,128,0) | Framebuffer response/descriptor, translation and aperture validation passed. |
| 3 | yellow (255,255,0) | First complete direct framebuffer fill; before UART/GDT/PMM. |
| 4 | lime (0,255,0) | GDT, TSS and normal IDT initialized. |
| 5 | cyan (0,255,255) | Boot memory map, required module and metadata validation completed. |
| 6 | blue (0,80,255) | PMM initialized. |
| 7 | violet (128,0,255) | Replacement page tables and framebuffer mapping prepared, before CR3. |
| 8 | magenta (255,0,255) | CR3 switched; safe active framebuffer translations established. |
| 9 | white (255,255,255) | Post-CR3 framebuffer translation validation acknowledged. |
| 10 | teal (0,128,128) | Interrupt controller and IRQ subsystem initialized. |
| 11 | dark green (0,128,0) | Normal main continuation ready after timer/interrupt bootstrap, before syscall/scheduler/storage. |

`kernel_main` actually enters earlier, before stage 4. Stage 11 denotes its post-bootstrap continuation, not a second C entry; this preserves the existing architecture while giving the requested final milestone a useful ordered meaning.

Failure screens contain the last-stage strip and a second 32-cell code strip at 1/4 screen height, most significant bit on the left, white=1/black=0. Exception background is red (255,0,0), code is the CPU vector; bit 31 marks a nested exception. Panic background is pink (255,64,192), code is FNV-1a32 of the exact panic reason; `panic-codes.csv` maps the early reasons and has been checked for collisions. No safety claim is made before trustworthy access or after mapping validation fails.

## Physical localization and buildable bisect plan

The first physical test should use the **entry probe** that freezes yellow at stage 3. If it remains blank, investigation stays at loader/kernel entry/inherited framebuffer validation; the new module request and image contents/layout are the earliest changed inputs. If it is yellow, use the progressive stage-11 image: the last color separates descriptor/TSS, memory/module validation, PMM/table construction, CR3, ACPI/ECAM/stack startup and interrupt startup. If it reaches dark green, the pre-storage bootstrap succeeds and later TTY clearing/startup must be considered separately.

There is no evidence-backed single most likely failing instruction yet. For a genuinely blank first paint, prioritize **loader/required-initramfs handling or inherited framebuffer validation**, rather than an altered CR3/PAT algorithm. For a paint that appears and is later erased, post-CR3 ACPI/PCI work and later TTY clear are separate candidates. The new pre-IDT TSS MSR is another changed early fault site, now guarded in diagnostic mode.

Flash the rebuilt baseline again as a control, then the unmodified HEAD image. HEAD bad on this machine places the regression in `ec9bc8e`; HEAD good places it in the later working delta. Only then is a source-subset bisect meaningful. Required module request/validation and image/initramfs packaging must remain a buildable unit; descriptor changes must remain consistent with syscall selector layout. No revision has been falsely marked physically good/bad from QEMU results.

## Validation and artifacts

The focused test `tests/EarlyFramebuffer.ps1` exercises all eleven frozen colors from the raw UEFI USB image with COM1 absent, checks actual display pixels and stage strips, and checks intentional page-fault, missing-response and pre-TSS invalid-opcode codes. The QEMU drive uses `snapshot=on`, as the existing USB boot suite does; using a read-only USB backing during harness development left the test in firmware, not kernel code.

Final full-suite status and artifact SHA-256 values are recorded in the accompanying `build/verification/physical-framebuffer/results.json` and `SHA256SUMS.txt`. `framebuffer-regressions.log` records the unchanged Phase 0–7A chain; `framebuffer-probe-tests.log` records the focused probe tests. Physical acceptance remains pending the user's observations.

The delivery directory is `build/verification/physical-framebuffer/`:

- **Flash first:** `seyrix-entry-probe-uefi.img` — freezes yellow at stage 3; built with `-EarlyFramebufferDiagnostic -BootCheckpoint 3 -DisableNvme`.
- `seyrix-progress-probe-uefi.img` — progresses through the milestones and freezes dark green at stage 11; built with `-EarlyFramebufferDiagnostic -BootCheckpoint 11 -DisableNvme`.
- `seyrix-baseline-60b876c-uefi.img` — clean rebuild of the user-confirmed known-good source, for a new control boot.
- `seyrix-head-ec9bc8e-uefi.img` — clean HEAD, excluding all working changes, for the committed-versus-uncommitted bisect boundary.

Each is a 128 MiB GPT/FAT32 x64 UEFI removable-media raw image, with image structure and included boot-file contents validated. No physical device was written during this investigation.
