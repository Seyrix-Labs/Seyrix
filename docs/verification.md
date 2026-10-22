# Seyrix verification

## Phase 2 â€” executed 2026-10-02

The full command below exited **0** under Windows PowerShell **5.1.19041.7725**,
without WSL. Clang/LLD **22.1.3**, xorriso **1.5.8.pl01**, QEMU **11.0.50**,
q35/TCG/one CPU/BIOS CD boot. Limine **v10.0.0** and its pinned commit/header
remain unchanged. The normal kernel and ISO were restored and retested after
every test image. Phase 3 was not implemented.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Phase2.ps1
```

| Executed check | Result | Evidence |
| --- | --- | --- |
| Clean build | PASS | Removed workspace build; rebuilt 16 C and 2 Assembly files; original C17 warnings-as-errors and static LLD validation retained |
| ELF/security and ISO | PASS | Four non-W+X LOAD segments; no interpreter/dynamic segment; higher-half executable entry; BIOS/EFI ISO creation |
| Normal boot | PASS | 64/128/256 MiB before regressions and again after restoring normal image; ordered initialization and no panic/exception |
| Controlled STI | PASS | Runtime IF checks before controller setup and after timer setup; serial ordering checked by Smoke |
| IRQ registration/removal | PASS | Null owner/handler, invalid line, reserved cascade and duplicate/conflicting registration rejected; wrong-owner mask/removal rejected; remove masks and clears callback; re-registration succeeds |
| Returning IRQ dispatch | PASS | INT33 invokes handler with IF clear, returns through saved frame; post-removal INT33 does not invoke removed handler; mutation from callback rejected |
| Invalid vectors | PASS | Validated 32/47; rejected 0/31/48/256; explicit Unrouted image executes INT48 and panics; QMP HLT=1/IF clear |
| Masks/cascade | PASS | All sources initially masked; slave IRQ8 enable/disable updates cascade; final PIC IMRs master=fe, slave=ff in QMP; only IRQ0 enabled |
| Physical timer masking | PASS | PIT channel 2 one-shot waits approximately 30 ms with IRQ0 masked and IF set; tick count unchanged; unmask followed by repeated physical delivery |
| Timer ownership/lifecycle | PASS | Duplicate init and conflicting IRQ0 owner rejected; shutdown/removal and duplicate shutdown tested; restart succeeds and unused IRQs stay masked |
| Interrupt state/synchronization | PASS | Nested saves with initial IF clear preserve clear state; nested distinct atomic spinlocks with initial IF set keep IF clear until outer release then restore set |
| PIT/monotonic time/EOI | PASS | Normal boot waits for at least 100 physical interrupts; ticks/time advance; acknowledged IRQ0 count equals ticks under IF=0 snapshot; repeated delivery requires PIC EOI |
| HLT wake-up/extended run | PASS | HLT waits between deliveries; extended snapshot ticks=0xc1e (3,102), time=31,020,465,300 ns; another 3,000 ticks after initial sample |
| Final CPU state | PASS | 128 MiB: HLT=1, RFL=00000202 (IF set), CPL=0, CS=0008, SS=0010, TR=0028, IDT limit=0fff; CR3=54000, CR0=80010011 (WP), EFER=0d00 (NXE) |
| Phase 0 regressions | PASS | Original panic/halt IF clear; missing compiler actionable rejection; wrong PanicTest expectation times out and is explicitly required to fail; ELF/static/security checks |
| Phase 1 exception regressions | PASS | Divide, InvalidOpcode, PageFault, Guard, StackOverflow, WriteProtect, NoExecute: all original complete-frame/vector/error/CR2 assertions and HLT/IF-clear checks retained and executed |
| Phase 1 memory/boot regressions | PASS | Normal PMM/VMM sanity; Memory exhaustion/usable-only/OOM/full recovery; MissingResponse and MalformedResponse panic tests; owned CR3 and guarded stack transition |
| PowerShell 5.1 compatibility | PASS | Entire Phase2 command (including complete Phase1 command) executed by powershell.exe; both transcripts record version |
| Restoration | PASS | Final normal build, ELF inspection, ISO and 64/128/256 MiB smoke tests passed |

**FAIL: none in the required suite.** The deliberate mismatched smoke expectation
is an expected rejection, not a passing boot. No regression assertion, compiler
warning or page protection was weakened. Normal completion now intentionally
requires IF set in idle; fatal paths still require IF clear.

Observed production initialization tail:

```text
Phase 1 foundations initialized.
Interrupt controller initialized.
IRQ subsystem initialized.
PASS: IRQ ownership, registration/removal, dispatch, vectors, masks, cascade.
PASS: Timer exclusive ownership, shutdown/restart, unused IRQ masking.
Timer initialized.
PASS: IF clear through Phase 2 initialization.
Interrupts enabled.
PASS: Hardware timer masking suppresses delivery with IF set.
PASS: Interrupt state restore and nested IRQ-safe spinlocks.
Timer ticks: 0x0000000000000066
Kernel time ns: 0x000000003ccc32c4
PASS: Timer delivery, monotonic time, EOI, HLT wake-up.
Phase 2 complete.
Entering kernel idle loop.
```

Generated evidence: `build/verification/phase1-suite.log`, `phase2-suite.log`;
`Extended-Timer-*`, `Unrouted-*`, `Phase2-Normal-64/128/256-*` serial/register/QEMU
logs and PIC logs for live timer images. All older regression modes also have
per-mode logs from the included Phase1 suite. Logs/artifacts remain Git-ignored.
Final deliverables: `build/seyrix-kernel.elf`, `build/seyrix.iso`, `build/kernel.map`.

Implementation inventory:

- Added `kernel/arch/x86_64/irq_state.c`, `pic.c`, `pit.c`: privileged IF helpers,
  isolated controller backend, PIT source, tick/time snapshots and masking fixture.
- Added `kernel/include/seyrix/irq.h`, `sync.h`, `time.h`: ownership/backend contracts,
  IRQ-safe atomic spinlock and generic time API.
- Added `kernel/interrupts/irq.c`, `irq_test.c`: registration/lifecycle/dispatch,
  callback/masking/synchronization/timer verification.
- Changed `kernel/arch/x86_64/interrupts.S`, `kernel/core/main.c`: returning IRQ
  path and controlled initialization/interrupt enablement/idle.
- Changed `scripts/Build.ps1`, `tests/Smoke.ps1`; added `tests/Phase2.ps1`:
  Timer/Unrouted modes, serial/QMP checks and full regression/restoration suite.
- Updated README, architecture, boot, build, roadmap, verification and interrupt
  README; added `docs/interrupts.md` with backend/timer/lifetime limitations.

Unresolved observed bugs: **none in the executed suite**. Architectural limits:
single CPU; immutable PIC routing and exclusive IRQ ownership; no APIC/IOAPIC
backend, shared IRQs or deadline-quality clock. Time counts delivered periods,
so masked/long-disabled intervals can lose/coalesce ticks. Callback removal is
safe only on the current single CPU; SMP requires lifetime synchronization.
PMM/VMM remain IF=0 APIs and are never called from timer callbacks. See
[contracts and limitations](interrupts.md) for the pending-edge removal rule,
boot-test channel 2 ownership and timer accuracy.

**UNTESTED:** UEFI and physical hardware (no configured firmware/hardware fixture);
other RAM sizes and emulation machines/accelerators (outside current suite);
physical IRQ1/slave delivery and spurious IRQ7/15 (no device/fault fixture; callback
dispatch is tested with software INT33); all-register sentinel preservation on
IRQ return (boot/frame return and repeated delivery tested, but no dedicated
sentinel fixture); NMI concurrency and IRQ-induced exception/stack exhaustion;
counter saturation/rollover (impractical runtime); oscillator accuracy against an
independent clock; APIC/IOAPIC and SMP (not implemented); PowerShell 7 rerun
(required compatibility run used 5.1). Previously untested Phase1 fixtures remain
untested. The extended run covers approximately 31 seconds of delivered time,
not an hours-long soak. No required BIOS/QEMU test was blocked.

Recommended Phase 3: single-CPU kernel threads, guarded per-thread stacks,
context-switch register preservation, basic scheduling, timer preemption and
sleep/wakeup with explicit lifecycle and race tests. Keep userspace, syscalls,
storage, networking and SMP deferred. Phase 3 has not begun.

---

The Phase 1 and Phase 0 sections below are historical records. Their original
normal-boot IF-clear behavior has been superseded by Phase 2 idle; their fatal-path
and memory/protection regression assertions were rerun above.

## Phase 1 â€” executed 2026-10-02

Final full-suite command exited **0** under Windows PowerShell
**5.1.19041.7725**, on Windows without WSL. Clang/LLD **22.1.3**, Windows xorriso
**1.5.8.pl01**, QEMU **11.0.50**, q35/TCG/one CPU/BIOS CD boot. Limine remains
**v10.0.0**, commit `648e33afd153bdbf780ba123e45997428796395d`; validation checked
its pin and unmodified tracked files. The vendored header was not changed.

| Executed check | Result | Exact evidence/behavior |
| --- | --- | --- |
| Clean/build/image | PASS | Workspace build removed, all 11 C and 2 Assembly sources rebuilt with original warnings-as-errors; static LLD link; BIOS/EFI ISO created |
| ELF regression | PASS | Four non-W+X LOAD segments, no interpreter/dynamic segment, executable higher-half entry `0xffffffff80001640` |
| Normal boot | PASS | 64, 128 and 256 MiB; all initialization stages ordered; PMM/VMM self-tests; final halt |
| GDT/TSS/IDT | PASS | Kernel SGDT/STR/SIDT checks; QMP CS=0008, SS=0010, TR=0028, GDT limit=0037, IDT limit=0fff |
| Paging/stack transition | PASS | Inherited CR3 `0x7e93000`, owned CR3 `0x54000`; QMP confirms owned root; final RSP `0xffffffff90010fe8` |
| CPU protection/halt | PASS | QMP CR0=`80010011` (WP), EFER=`0d00` (NXE), CPL=0, HLT=1, RFL=`00000002` (IF clear) |
| Divide | PASS | Vector 0, synthetic error 0, saved RAX=1/RCX=0; complete register frame; halt |
| InvalidOpcode | PASS | Vector 6, synthetic error 0; full diagnostic and halt |
| PageFault | PASS | Vector 14, CPU error `0x2`, CR2=`0xffffffffa0000000`; halt |
| Guard | PASS | Vector 14, CPU error `0x2`, CR2=`0xffffffff90000800`; halt |
| StackOverflow | PASS | RSP forced to `0xffffffff90000020`; delivery faults on guard, vector 8/error 0 handled using DF IST, diagnostic and halt instead of reset |
| WriteProtect | PASS | Supervisor write to present read-only page faults: vector 14/error `0x3`, CR2=`0xffffffffa0000000` |
| NoExecute | PASS | Execute from present NX page faults: vector 14/error `0x11`, RIP/CR2=`0xffffffffa0000000` |
| PMM normal sanity | PASS | 32 distinct aligned frames; independent first/last-word writes; free count restored; invalid, reservation and double frees rejected |
| Memory exhaustion | PASS | `0x7cff` = 31,999 free frames exhausted; every allocated frame checked against usable map and metadata exclusion; OOM returns zero; full free count recovered |
| VMM primitives | PASS | Absent/query/map/duplicate rejection, translated byte offset, writable NX alias access, unmap/query, read-only remap, W+X/unaligned/noncanonical rejection; guard absent |
| MissingResponse | PASS | Locally null memory response -> `SEYRIX PANIC: Missing required Limine response`; halt |
| MalformedResponse | PASS | Locally empty response -> `SEYRIX PANIC: Malformed Limine memory map`; halt |
| Phase 0 panic regression | PASS | Original `-PanicTest` emits `SEYRIX PANIC: Phase 0 panic self-test`; HLT=1 and IF clear |
| Missing compiler regression | PASS | Invalid SEYRIX_CLANG rejected with expected actionable error; environment restored |
| Smoke negative control | PASS | Panic expectation against normal ISO fails with timeout; suite explicitly requires that failure |
| Final deliverable | PASS | Normal kernel/ISO rebuilt, ELF inspected and normal boot retested after fault images and negative control |

All fault smoke tests require the expected name, vector, error, CS/SS, RIP,
RFLAGS, RSP and every saved GPR, plus CR2 for page faults. They require complete
serial diagnostics followed by a living halted QEMU CPU with IF clear. A guest
reset, timeout, unexpected panic or wrong frame causes a failure. The deliberate
negative control timeout in the transcript is an expected test result.

Observed final 128 MiB normal serial output:

```text
Seyrix Kernel
Architecture: x86_64
Kernel initialization started.
GDT initialized.
TSS initialized.
IDT initialized.
Exception handlers installed.
Memory regions: 0x0000000000000010
Usable bytes: 0x0000000007d89000
Reserved bytes: 0x0000000310075400
ACPI reclaimable bytes: 0x0000000000000000
ACPI NVS bytes: 0x0000000000000000
Bad bytes: 0x0000000000000000
Bootloader reserved bytes: 0x00000000001d9000
Kernel/modules bytes: 0x000000000001b000
Framebuffer bytes: 0x00000000003e8000
Memory map validated.
PMM metadata physical: 0x0000000000052000
PMM free frames: 0x0000000000007d87
Physical memory manager initialized.
Inherited CR3: 0x0000000007e93000
Seyrix CR3: 0x0000000000054000
Paging initialized.
Kernel stack protection initialized.
PASS: PMM allocation/free, isolation, reservations, invalid/double free.
PASS: VMM map/unmap/query, alias access, remap, permissions, guard absent.
Phase 1 complete; halting CPU.
```

Reserved bytes include firmware/MMIO address ranges, not an estimate of installed
RAM. Addresses and counts depend on the build and firmware layout.

Exact reproduction from repository root:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Phase1.ps1
```

The suite closes only its own QEMU instances. Close any interactive QEMU holding
`build/seyrix.iso` before cleanup. During implementation, an older interactive
Phase 0 instance locked this ISO; it was identified by command line and closed,
then clean verification succeeded. That initial cleanup failure was not counted
as a passing clean test.

Individual tests (replace PageFault with the desired mode):

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/Build.ps1 -Test PageFault
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Inspect-Elf.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/New-Image.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Smoke.ps1 -Test PageFault
# Restore normal:
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/Build.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/New-Image.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Smoke.ps1
```

Modes: Normal, Divide, InvalidOpcode, PageFault, Guard, StackOverflow,
WriteProtect, NoExecute, MissingResponse, MalformedResponse, Memory.
The Phase 0 panic commands remain `Build.ps1 -PanicTest`, `New-Image.ps1`,
`Smoke.ps1 -PanicTest`. Boot RAM can be selected with `Smoke.ps1 -MemoryMiB 256`.

Final artifacts: `build/seyrix-kernel.elf`, `build/seyrix.iso`, `build/kernel.map`.
Evidence: `build/verification/phase1-suite.log`; for each mode, `*-serial.log`,
`*-registers.log`, `*-qemu.log`. Normal variants use Normal-64/128/256, the restored
image Final-Normal, and panic Panic. Negative-Smoke has serial/QEMU logs only,
because timeout occurs before register inspection. These are ignored generated
files. `build/smoke-*` contains the final repeated normal smoke result.

Implemented architecture and file inventory:

- Added `kernel/arch/x86_64/descriptors.c`, `interrupts.S`, `paging.c`:
  GDT/TSS/IDT, normalized stubs, owned four-level mapping and guarded stacks.
- Changed `kernel/arch/x86_64/boot.c`, `cpu.S`, `linker.ld`: required protocol
  requests/validation/copy, descriptor/stack helpers, page-aligned section bounds.
- Added `kernel/interrupts/exceptions.c`, `kernel/memory/pmm.c`, `vmm_test.c`:
  fault reporting, physical allocation and mapping tests.
- Added `kernel/core/log.c`, `string.c`; changed `kernel/core/main.c`:
  serial hex formatting, freestanding compiler memory helpers, ordered boot.
- Added `kernel/include/seyrix/boot.h`, `cpu.h`, `log.h`, `pmm.h`, `vmm.h`:
  subsystem contracts, normalized frame and ownership requirements.
- Changed `scripts/Build.ps1`, `tests/Smoke.ps1`; added `tests/Phase1.ps1`:
  explicit fault images, serial/QMP assertions, clean reproducible suite.
- Updated README.md, docs/architecture.md, boot.md, build.md, memory.md,
  roadmap.md, verification.md, kernel/memory/README.md and
  kernel/interrupts/README.md to distinguish implementation from plans.

Unresolved limitations/risks: no observed failure in the final required suite.
Operations are single-CPU/IF=0; there are no SMP locks or TLB shootdowns. Loader
memory is deliberately never reclaimed, and empty owned page tables are retained.
The map limit is 512 entries; PMM bitmaps scale with highest usable PFN and need
contiguous metadata storage. Corrupted accessible loader pointers are not a
security boundary. A second fault on an unusable DF IST can still triple-fault;
stack guards do not catch arbitrary jumps over a guard. See memory.md for details.

**UNTESTED:** UEFI (no firmware image configured), physical hardware, RAM sizes
outside 64/128/256 MiB, deliberately adversarial sparse maps, actual loaded
modules, NMI/machine-check delivery, remaining exception vectors, nested diagnostic
fault injection, CPU configurations lacking NX, inherited global TLB entries
(PGE was already clear), and VMM OOM rollback. Other malformed-map branches
(overlap/overflow/bad pointers/revisions) are implemented but not individually
injected. These require additional test fixtures or environments; no required
BIOS/QEMU Phase 1 test was blocked. SMP and hardware IRQ execution are outside
this phase and intentionally not implemented. Phase 1 was not additionally
rerun under PowerShell 7; its original Phase 0 results below are historical.

Recommended Phase 2: interrupt-controller/timer bring-up, synchronization and
explicit resource ownership, then single-CPU kernel threads and a basic scheduler.
Keep userspace, syscalls and broader subsystems deferred. Phase 2 has not begun.

---

The following is the historical Phase 0 record. Its old generated logs have been
superseded by the Phase 1 suite; the original panic, ELF, halt, tool-error and
negative-control contracts were executed again above.

# Phase 0 verification â€” 2026-10-02

Executed on Windows, using PowerShell 7 and Windows PowerShell 5.1. No WSL.

Tool versions observed:

- Clang 22.1.3 and LLD 22.1.3.
- xorriso 1.5.8.pl01 (Windows Cygwin build).
- QEMU 11.0.50, TCG, q35, one CPU, 128 MiB, BIOS CD boot.
- Limine v10.0.0 binary commit `648e33afd153bdbf780ba123e45997428796395d`.

Executed results:

| Check | Result | Evidence |
| --- | --- | --- |
| Tool validation | PASS | Versions queried; pinned Limine checkout checked |
| Freestanding C17 compilation | PASS | Four C files; warnings treated as errors |
| x86-64 Assembly compilation | PASS | Clang assembled `cpu.S` to ELF object |
| LLD static linking | PASS | No undefined symbols or host libraries |
| ELF structure | PASS | x86-64 executable, entry `0xffffffff80001000`, four LOAD segments, no W+X or interpreter/dynamic segment |
| ISO creation | PASS | xorriso produced BIOS/EFI El Torito image |
| QEMU startup and kernel C entry | PASS | Identifying messages emitted by C core after architecture initialization |
| Normal serial boot | PASS | All four expected lines, in order, no panic |
| Normal CPU halt | PASS | QMP register inspection: `HLT=1`, `RFL=00000002`, CPL 0 |
| Panic path | PASS | Test build emitted expected panic; QMP confirmed halt and disabled interrupts |
| PowerShell 5.1 compatibility | PASS | Build, ELF inspection, image creation, normal/panic smoke and cleanup executed |
| Missing compiler detection | PASS | Invalid `SEYRIX_CLANG` path rejected with actionable error |
| Smoke negative control | PASS | Panic expectation against normal image timed out and failed |
| Cleanup and rebuild | PASS | Build directory removed; complete build/image/test repeated |
| Final deliverable | PASS | Normal kernel rebuilt and retested after panic build |

Observed normal serial output:

```text
Seyrix Kernel
Architecture: x86_64
Kernel initialization started.
Phase 0 complete; halting CPU.
```

Observed panic output:

```text
SEYRIX PANIC: Phase 0 panic self-test
```

Final artifacts: `build/seyrix-kernel.elf`, `build/seyrix.iso`, `build/kernel.map`.
Logs: `build/smoke-serial.log`, `build/smoke-registers.log`, `build/smoke-qemu.log`;
panic evidence preserved in `build/panic-serial.log` and `build/panic-registers.log`.
Artifacts/logs are ignored by Git and regenerated by the workflow.

Not tested: UEFI execution (no firmware path selected), physical hardware, other
UARTs, SMP, and NMI/exception handling. EFI assets being present in the ISO are
not proof of UEFI execution. None are required for the Phase 0 BIOS/QEMU milestone.
No required verification was blocked by a missing dependency.

Exact local reproduction, from the repository root:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/Fetch-Limine.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/Validate-Tools.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/Build.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Inspect-Elf.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/New-Image.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Smoke.ps1
```

QEMU's register-output format is the smoke test's halt-inspection dependency;
unexpected formats fail explicitly. A localhost ephemeral monitor port is selected;
a port allocation race also fails the test. The kernel itself has no dependency
on QMP or the test monitor.

## Phase 3 (2026-10-04)

Scheduler/kernel-thread implementation and complete Phase 0â€“2 regressions passed.
See [scheduler documentation](scheduler.md) for executed commands, exact
statistics, preserved evidence, verification limits and deferred hardening.

## Phase 4 â€” executed 2026-10-04

`./tests/Phase4.ps1 -SkipClean` was actually invoked and returned successfully,
including the complete Phase0â€“3 regression suite. All kernel sources were rebuilt
under the original C17 warning/error and ELF protection flags. The final normal
ELF/ISO was restored and verified at 64/128/256 MiB under BIOS/q35/TCG, one CPU.

CPL3 CS=0x1b/SS=0x23, the independent INT 128 return handshake, non-yielding PIT
userspace preemption, private-memory rejection in both directions, kernel
read/write/execute rejection, code RO, data/stack NX, lower PUSH/upper stack guards,
user-fault containment and exact deferred process recovery all passed.

Representative final 128 MiB run: 1626 Phase4 ticks, 41884 cumulative context
switches (including Phase3), 346 user switches, 584 scheduler CR3 changes,
246 test gateway entries, 856 user PIT observations, ten contained user faults,
134 processes created/terminated/reaped, PMM baseline/final 31891/31891, zero
invariant failures. Mixed stress recreated 20 processes while user/kernel CPU
workers remained live; 100 further healthy lifecycle cycles followed the faults.

See [process contracts](processes.md) and [process contracts](processes.md).
Evidence: build/verification/phase1-suite.log, phase2-suite.log and
Phase2-Normal-{64,128,256}-{serial,registers,pic,qemu}.log. The gateway remains a
Phase4 test mechanism; the native syscall and ELF path is covered below.

## Phase 5A â€” executed 2026-10-05

`tests/Phase5A.ps1` completed from a clean workspace build. It ran the complete
Phase 0â€“4 regression suite, then the native ELF/syscall acceptance at 64, 128,
and 256 MiB, and rebuilt/restored the normal ISO. `tests/Inspect-Elf.ps1`
validated the kernel and standalone hello program: four and two non-W+X LOAD
segments respectively; the app entry is `0x400000`.

The representative 128 MiB run observed 20 independently loaded native app
cycles, 240 syscall dispatches, 20 `Hello from Seyrix userspace` writes, unknown
syscall and bad-pointer errors, cross-page copy-in, ELF negative cases, and
SYS_exit deferred teardown. User fault delta was 0. PMM baseline/final was
31891/31891 frames (`0x7c93`) after exact checks on each app cycle. Phase 4
regressions retained 246 INT 128 test transitions, 10 contained faults, and
matching process lifecycle counts; invariant failures remained 0.

Full-suite evidence: `build/verification/phase5a-suite.log` and
`Phase5A-{64,128,256}-{serial,registers,qemu}.log`. The complete wrapper passed
under Windows PowerShell 5.1.19041.7725 and PowerShell 7.6.5. Only BIOS/QEMU was
run; UEFI and physical hardware remain unverified. Phase 5B was not started.

## Phase 5B â€” executed 2026-10-05

`tests/Phase5B.ps1` passed from a clean build under Windows PowerShell
5.1.19041.7725, including the complete unchanged Phase 0â€“5A regression chain,
all fault/panic/negative controls, PMM exhaustion, extended timer tests and
64/128/256 MiB matrices. It validated the seven-record, 23,097-byte SXR1 image,
compared both packaged ELF executables byte-for-byte with fresh outputs, and
ran the dedicated Phase 5B matrix before restoring the normal BIOS boot ISO.

| RAM MiB | PMM baseline/final | Filetest cycles | Phase 5B calls | Final handles | New user faults |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 64 | 15526 / 15526 | 20 | 7920 | 0 | 0 |
| 128 | 31877 / 31877 | 20 | 7920 | 0 | 0 |
| 256 | 64579 / 64579 | 20 | 7920 | 0 | 0 |

Every reap checks exact counts. Each app compares actual release/readme bytes,
tests safe buffer/path/descriptor/seek errors, repeats 100 open/read/close
cycles, exhausts 29 descriptor slots and leaves them open at exit. Kernel
tests check all 64 handle slots, process-local isolation and 20 malformed
archive fixtures. Prior hello retains 20 runs and exactly 240 calls; invariant
failures remain zero. Evidence: `build/verification/phase5b-suite.log` and
`Phase5B-{64,128,256}-{serial,registers,qemu}.log`, plus the prior wrapper logs.
The framebuffer layout suite also passed 66 cases and glyph coverage.
See [VFS documentation](vfs.md) for file inventory, exact ownership,
negative cases and limits. Phase 5C was not started.

Supplementary `tests/Framebuffer.ps1` passed framebuffer drawing and no-VGA
fallback. `tests/NoSerialFramebuffer.ps1` passed with COM1 removed, producing
the same final framebuffer bytes as the verified serial boot. Normal ISO
restoration was retained; artifact hashes are in
`build/verification/phase5b-artifacts.json`.

## Phase 5C verification

Run tests/Phase5C.ps1 under Windows PowerShell 5.1. It invokes Phase5B's complete
Phase0â€“5A chain with the explicit regression boot mode, retains every assertion,
then strictly rebuilds/inspects/packages the normal image and runs the interactive
64/128/256 MiB matrix. Its finally block restores the normal interactive image.

Interactive.ps1 uses loopback QMP/HMP sendkey with actual PS/2 key transitions.
It never writes shell memory or kernel input queues. It checks actual command
contents, expected execution multiplicity, framebuffer glyph pixels and cleared
screen, native negative assertions, child faults, measured PMM equality, VFS
handles, process slots, keyboard IRQ counts and stdin blocking ticks. Evidence
is saved as build/phase5c-*-serial.log and framebuffer PPM captures. Native
negative tests are source-line assertions, not unconditional pass markers.

## Phase 6A verification

`tests/Phase6A.ps1` runs the unchanged Phase0â€“5C chain before the USB tests,
including all previous warning, ELF permission, CPU fault, PMM/VMM, scheduler,
process, syscall/VFS and PS/2 interactive assertions. It restores a normal
interactive image in its finally block.

`tests/UsbKeyboard.ps1` boots `q35,i8042=off` with `qemu-xhci,id=xhci,msi=off,
msix=off` and `usb-kbd,bus=xhci.0`. HMP sendkey drives the emulated USB keyboard,
with no PS/2 controller in the machine. The test runs help, ls /, cat of the
release file, echo usb works, hello, Shift/Backspace/punctuation, blocked stdin
negative tests, repeated execution and a 250-character command. Assertions check
independent command output, initialization milestones, actual xHCI interrupt
and HID report counts, zero IRQ1 acknowledgements, zero USB errors/drops/kernel
invariant failures, exact shell PMM recovery and all initialization frame use
accounted by resident DMA and MMIO table pages. The matrix is 64/128/256 MiB
BIOS plus 128 MiB UEFI, a full-speed USB1 keyboard run and a raw USB disk boot.
The raw disk is loaded by EDK2 firmware; kernel USB mass storage remains
unimplemented. `-Trace` optionally records QEMU xHCI tracing.

`tests/UsbNegative.ps1` compiles isolated test-only faults for BAR rejection,
reset/CNR deadlines, unsupported capabilities, a real erroneous xHCI command
and dropped command completion. Every boot must reach the shell, show the
specific rejection and account/rollback DMA frames. Normal builds use fault
mode zero. In-kernel fixtures exercise BAR parsing, two ring cycle transitions,
command-error/unexpected/stale event matching, descriptor truncation/lengths/
endpoints/unsupported HID, malformed reports, six simultaneous keys, modifiers
and one thousand identical held-key reports. Prior PS/2 runs establish the
no-xHCI case without replacing those tests.

Physical acceptance is not inferred from QEMU. Use the normal interactive ISO
or the existing USB image script on the target machine with a boot-connected
keyboard. Framebuffer milestones distinguish MMIO/reset/rings/run/port/address/
descriptor/configuration/HID/input stages without COM1. Verify help, ls /,
cat /etc/seyrix-release, echo usb works and hello with visible echo, Enter and
Backspace. Record controller/firmware, keyboard, root-port or hub topology,
milestones and actual results in phase6a-report.md. A hub diagnostic or unsupported
INTx route is an implementation gap requiring measured follow-up, not acceptance.

Phase6B.1: `tests/Acpi.ps1` exercises production parser and GSI-range validation.
`tests/Phase6B1.ps1` builds a focused image, boots BIOS/UEFI q35, compares QMP-dumped
firmware against guest parsed state, and proves controlled IOAPIC PIT delivery,
EOI, masking, vector ownership/exhaustion/release and exact post-init PMM recovery.
BIOS covers 64/128/256 MiB; UEFI covers 128/256 MiB and records pinned Limine's
64 MiB pre-entry OOM separately. Optional `-NoSerial` and `-NoVga` are supported.
No-COM1 reads completion directly from guest virtual memory and captures display
evidence; it cannot pass using a stale serial message or snapshot.

`tests/Phase6B.ps1` runs the full unchanged Phase0â€“6A wrapper, followed by focused
tests and BIOS 128 MiB no-COM1/no-VGA cases. It restores normal ISO/raw USB images
in finally. PCI INTx firmware routing and USB hubs remain deferred. ECAM is covered by the separate Phase6B.2 suite below.
See [ACPI](acpi.md) and [APIC](apic.md).

Phase6B.2: `tests/Phase6B2.ps1` first runs Phase6B.ps1 (the complete Phase0-6B.1
chain), then ECAM and forced-legacy PCI runtime fixtures across BIOS/UEFI and
64/128/256 MiB. `-RuntimeOnly` selects focused verification and is not a full
regression pass. Known UEFI 64 MiB Limine failures are explicitly unsupported.
The suite compares configuration values and adjacent fields, checks multifunction
xHCI discovery, tests two independent MSI/MSI-X owners, release/quarantine and
negative layout/config fixtures, then runs unchanged real USB INTx/MSI/dual-MSI-X
shell tests on both configuration backends. Logs reside in build/verification/
phase6b2; generic production code is used for all exercised operations.
Synthetic IRQ dispatch proves dispatch ownership, not physical MSI delivery;
unchanged UsbKeyboard.ps1 provides the latter. See phase6b2-report.md for results.


`tests/Pci.ps1` compiles the production generic PCI/IRQ sources into a CRT-free
Windows DLL, using controlled configuration, allocator and MMIO boundaries.
It verifies that passive enumeration performs zero configuration writes and
reports assigned BAR bases with unknown sizes; the separate active sizing API
is exercised against a mock mask and restores the original BAR/command values.
It also programs an MSI-X table starting eight bytes before a 4 KiB boundary,
verifies both table pages and the entry masks/data, and checks independent
dispatch and rollback while a second owner remains live. These are model
fixtures; runtime BAR mapping overlap/range/NX checks and real USB MSI-X
delivery are verified separately. The same script builds `pci_mapping.c` against
a deterministic VMM mock to exercise bounds, RAM/physical/virtual overlap,
borrow-token lifetime, successful rollback, and failed-rollback quarantine.

## Phase 6B.3

Run `tests/Phase6B3.ps1` for the Phase0-6B.2 chain followed by bounded routing,
bridge ancestry/swizzling, assigned link and direct-GSI fixtures, production
shared IOAPIC lifecycle tests, and live forced-INTx xHCI keyboard tests. Use
`-RuntimeOnly` to omit the earlier-phase chain during focused iteration.
Results and raw serial logs live in `build/verification/phase6b3`; host fixture
results also use `build/verification/phase6b3-host.json`. Synthetic host results
are distinguished from QEMU hardware command completions and keyboard sessions.
The live checks compare claimed/total/LAPIC EOI counts, reject unclaimed storms,
require zero polled completions, and preserve exact PMM/process/handle invariants.
Firmware replacement fixtures are test-only DSDTs injected through a loopback TCG GDB stub at the `acpi_init` entry breakpoint. Signatures, checksums, original allocation size and physical readback are verified before resuming;
production images contain no route overrides. The report records unsupported
firmware forms and any earlier regression limitations separately from passes.

## Phase 6B.4

Run `tests/Phase6B4.ps1` for the complete Phase 0–6B.3 chain followed by the USB
topology matrix; `-RuntimeOnly` explicitly selects focused coverage. Each USB VM
uses `q35,i8042=off`. BIOS/UEFI runs cover direct, one/two hubs, low-bandwidth
full-speed keyboard through hubs, two independent keyboards, root/hub-child
unplug/replug, connect after boot and input on the second xHCI controller. All shell
cases assert exact PMM recovery, zero dropped keys/errors/invariants and process/
handle recovery. The measured topology worker is a fourth resident kernel thread.

`UsbTopology.ps1` loads the production USB descriptor/route parser into a host DLL
and tests composite interface selection, malformed boundaries, hub descriptors,
missing/wrong endpoints and excessive routes. Hardware boundary doubles run the
production `xhci_device.c` enumeration/retirement code to check root/hub reset
timeouts, disappearing children, TT contexts, pending report suppression, forced stopped-event bounds, recursive
detach, Stop/Disable uncertainty quarantine and the verified Stop-versus-halt race and fixed pool reuse. Kernel capability self-tests execute
production Supported Protocol traversal with USB3-first groups, nonstandard USB2
PSIV IDs, range/overlap/PSI failures. `UsbTopologyRejected.ps1` rejects a third
external hub with no keyboard producer and a surviving shell. Existing
`UsbNegative.ps1` covers controller reset/CNR/command/completion failures.

Evidence is saved under `build/verification`; the wrapper writes a PASS JSON only
when its selected scope finishes. Put redirected full-suite output outside `build`,
which the Phase 0 chain cleans. Composite fixtures are host parser tests, not live
QEMU composite devices. QEMU's hubs are full-speed; high-speed TT execution and new
physical machine coverage remain pending. USB mouse remains deferred until
desktop/windowing.

## Phase 7A storage verification

`tests/Phase7A.ps1` chains the existing Phase0-6B.4 regressions, production
block/GPT/CAP/namespace/PRP native tests, production controller fault tests and
production PMM/DMA native tests. It then runs BIOS/UEFI, 512/4096-byte and
single/dual-controller combinations, with sparse multiple namespaces in dual
cases. The wrapper restores a normal image in finally. RuntimeOnly reports
focused scope explicitly.

Guest fixtures are deterministic raw GPT images opened read-only by QEMU.
Tests exercise PRP1/PRP2/128 KiB PRP lists, unaligned caller bounce, partition
ends, boundary rejection and stress. Teardown asserts exact PMM recovery except
measured retained page tables, zero DMA/quarantine, zero IRQ/file handles and
processes, bootstrap/idle threads only, an empty registry and zero invariants
failed. Native faults cover CAP/page/ready/fatal/Identify/namespace/CID/status,
timeouts, queue wrap/full, IRQ failure and uncertain-DMA quarantine. GPT tests
reject signatures, CRCs, bounds/overflow, overlaps and malformed UTF-16.
Evidence is under build/verification/phase7a. Physical NVMe is untested;
IRQ-mode feasibility and final regression status are in phase7a-report.md.
