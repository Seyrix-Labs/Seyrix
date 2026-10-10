# Phase 7F — Physical Hardware Reliability and Boot Stabilization

## Status

Physical boot acceptance is **PASS**, based on results explicitly confirmed by the user: 20 consecutive successful physical boots, comprising 10 cold boots and 10 warm boots. No intermittent black screen occurred during that sequence. The original intermittent physical UEFI blank-screen root cause remains unresolved because no failing physical checkpoint capture exists and the successful sequence does not identify the earlier cause.

These are user-confirmed physical results, separate from the automated evidence below. Per-cycle keyboard input, `power status`, and reboot/shutdown actions were not explicitly confirmed for Phase 7F and remain unverified. Physical reboot and shutdown were previously confirmed by the user during Phase 7E. This task did not perform physical reboot, shutdown, storage writes, or device access.

Automated results and final hashes are recorded below after verification.

## Initial architecture and dependency audit

The working tree already contained uncommitted Phase 7D/7E storage, console, DMA quarantine, authorization, and power changes. Those changes were retained. Existing opt-in framebuffer probes, descriptor checkpoints, and physical authorization traces were diagnostic modes rather than a uniform production checkpoint journal.

The actual production dependency order is:

1. Limine enters `seyrix_entry`; IF is cleared. Optional serial initialization precedes ordinary early framebuffer acquisition. Limine base revision is checked before kernel initialization.
2. GDT, diagnostic IDT, TSS, and full IDT are installed. The existing descriptor-transition assembly and IST ownership remain unchanged.
3. Required Limine responses, reserved metadata ownership, memory-map overlap/overflow, kernel/module coverage, four-level paging, and initramfs are validated before PMM allocation.
4. PMM initializes. VMM constructs protected kernel tables and maps the framebuffer aperture. The inherited global-page flag is cleared before CR3 changes; framebuffer output switches to its owned mapping afterward. Kernel memory permissions remain validated.
5. ACPI is discovered; PCI configuration backends are prepared. A guarded kernel stack is allocated and entered.
6. Interrupt controller and IRQ subsystem initialize with IF clear. PIT initializes; IF is enabled. The new bounded liveness check proves a delivered timer period before continuing.
7. Syscalls and scheduler initialize. Production preemption is enabled.
8. NVMe, AHCI, and VirtIO discovery enumerate PCI independently. PCI enumeration therefore occurs multiple times rather than once before every driver.
9. VFS/initramfs mount, TTY, generic keyboard and PS/2 initialize. USB/xHCI discovery, control requests, supported-device setup, and topology startup follow.
10. The shell ELF is loaded into a new process and a user thread starts. Shell readiness is recorded only when that particular process issues its first validated stdin read, after its welcome text and prompt.

Special regression and isolated physical authorization paths have different terminal behavior. They intentionally need not reach the shell. Their existing modes and acceptance authorization remain intact.

## Confirmed defects and unverified hypotheses

Confirmed diagnostic defect: COM1 loopback initialization read its receive register immediately after transmission. A physical UART can receive the byte later, causing a false unavailable result. Initialization now polls receive-ready with a fixed independent ceiling; it neither allocates nor requires a clock or IRQ. Floating all-ones UART reads and stalled transmission disable serial diagnostics without stopping boot. This defect does not establish the physical blank-screen cause.

Confirmed observability gap: existing traces did not provide consistent entered/completed events, a production RAM journal, and an explicit last-completed stage. These are now available.

Confirmed initialization invariant gap: setting IF did not itself prove actual timer delivery before IRQ-dependent storage initialization. The new liveness check observes a tick transition with a finite iteration ceiling and panics if delivery is unavailable. It is a readiness test, not a fixed delay.

Regression found during this work: the first checkpoint overlay continued drawing after TTY had cached its pixels. The Phase 5C exact-pixel test failed at `(2,0)` because direct writes bypassed that cache. The final overlay stops at TTY takeover, before user-space output. RAM and serial recording continue. This was a Phase 7F prototype regression, not evidence for the previously observed physical blank screen. The affected historical console and USB fixtures are rerun by `Phase7FConsoleRegression.ps1`.

Historical compatibility issues found during verification: Phase 7A/7C1 expected NVMe shutdown to unload the block registry and DMA. Phase 7E terminal shutdown intentionally retains those resources until reset. The read-only regression builds now explicitly retire them only after successful quiesce and preflight checks for references, dirty/uncertain/outstanding writes, enabled/busy queues, live RDY/bus mastering, and quarantined DMA. This helper is absent from production builds and issues no administrative queue commands. Native tests prove rejection preserves ownership and successful retirement submits no commands. The FAT32 native fixture also lacked IRQ-save/restore symbols used by the existing block durability layer; single-threaded fixture stubs restore that fixture's linkage without changing production synchronization.

Framebuffer selection, inherited mappings, descriptor transitions, USB routing, bootloader behavior, USB media reads, firmware state, and kernel faults remain possible physical hypotheses. No evidence identifies one as the intermittent failure cause. A failure before kernel entry cannot be attributed to a kernel stage that never ran.

## Files added and modified by Phase 7F

Added:

- `kernel/include/seyrix/boot_checkpoint.h`
- `kernel/core/boot_checkpoint.c`
- `tests/phase7f_qemu.py`
- `tests/Phase7F.ps1`
- `tests/Phase7FRegression.ps1`
- `tests/Phase7FConsoleRegression.ps1`
- `tests/serial_boot_host.c`
- `tests/SerialBootHost.ps1`
- `docs/phase7f-report.md`

Modified for this phase:

- `kernel/arch/x86_64/boot.c`: handoff/framebuffer events and missing-framebuffer injection.
- `kernel/arch/x86_64/serial.c`: bounded receive readiness and absent/disappearing UART handling.
- `kernel/arch/x86_64/paging.c`: CR3 transition events.
- `kernel/core/main.c`: dependency-order instrumentation, timer IRQ liveness, and shell-process registration.
- `kernel/core/panic.c`: terminal event and last-completed diagnostic.
- `kernel/drivers/framebuffer.c`, `kernel/include/seyrix/framebuffer.h`: bounded direct status rendering and availability query.
- `kernel/drivers/pci.c`: traversal events.
- `kernel/syscall/tty_syscalls.c`: readiness after validated stdin arguments for the registered shell process.
- `scripts/Build.ps1`: checkpoint source and `-NoFramebuffer` fault build.
- `tests/pci_host.c`: a checkpoint sink for the native PCI fixture.
- `kernel/drivers/nvme.c`, `kernel/include/seyrix/nvme.h`: guarded test-build retirement after terminal quiesce; production shutdown remains unchanged.
- `tests/nvme_host.c`, `tests/NvmeHost.ps1`: regression retirement ownership/durability/quarantine guards and no-command assertion.
- `tests/fat32_host.c`: IRQ stubs for the single-threaded native fixture.

Other pre-existing dirty files are not Phase 7F edits.

## Boot checkpoint design

`boot_evidence` is a fixed 64-byte RAM summary with a magic number, 64-bit sequence, current stage/event, last completed stage, completed-stage mask, unavailable-stage mask, and registered shell PID. `boot_records` retains the latest 128 fixed 8-byte events in a ring, with no dynamic allocation. Record sequence numbers permit reconstruction after wrapping. RAM evidence persists through TTY clears and ordinary later initialization; it does not persist through power loss or reboot.

Events are `enter=1`, `done=2`, `unavailable=3`, and `fatal=4`. An entered stage never advances `last_completed`. `done` means the initialization operation returned normally and completed its safe discovery phase; it does not claim that every optional device exists or was accepted. Native driver diagnostics report individual rejections and quarantine. Missing framebuffer and missing USB controller are explicitly unavailable. Required memory, descriptor, paging, IRQ, timer, and shell invariants remain fatal.

The earliest RAM event is recorded immediately after entry clears IF. Serial output is optional and bounded by the UART driver; the initial event precedes serial initialization and remains in RAM even when no serial transcript contains it. Each later event emits `BOOT <stage-name> <event-name>` when serial is usable. Panic also emits `BOOT last-completed <name>`.

When validated pixels are available, production boot renders `BOOT NN EN LAST NN` in a fixed 228-by-18-pixel area using existing original glyphs and pixel-format handling. Rendering allocates nothing, sleeps nowhere, and does not require IRQs or the console model. It is inert without a framebuffer. Legacy opt-in early framebuffer, console-visibility, and startup-stop diagnostic modes retain their own visuals. Normal direct rendering stops when TTY takes ownership. Subsequent native driver diagnostics use the ordinary framebuffer console; RAM and serial checkpoint events continue through shell readiness. A fatal event redraws the terminal status.

Numeric stage key:

| ID | Stage | ID | Stage |
|---|---|---|---|
| 01 | Limine handoff | 15 | Timer initialization |
| 02 | Early framebuffer | 16 | Scheduler |
| 03 | GDT | 17 | NVMe discovery |
| 04 | Diagnostic IDT | 18 | AHCI discovery |
| 05 | TSS | 19 | VirtIO discovery |
| 06 | Full IDT | 20 | VFS/initramfs |
| 07 | Limine response validation | 21 | TTY |
| 08 | PMM | 22 | Generic keyboard |
| 09 | VMM | 23 | USB/xHCI discovery |
| 10 | CR3 transition | 24 | Shell process startup |
| 11 | ACPI | 25 | Shell stdin readiness |
| 12 | PCI configuration | 26 | PCI enumeration |
| 13 | Guarded stack transition | 27 | Actual timer IRQ delivery |
| 14 | Interrupt controller/IRQ subsystem | | |

The numeric IDs are identifiers, not a promised execution order. For example, stage 27 runs before scheduler initialization, and stage 26 runs inside driver discovery.

## Hardware waits, mapping, routing, and recovery audit

Existing hardware wait bounds were retained rather than replaced with unexplained delays:

| Path | Existing bound and failure behavior |
|---|---|
| COM1 | 1,000,000 iterations per receive/transmit wait; unavailable/stalled serial becomes disabled. New receive-ready handling has the same independent ceiling. |
| Timer boot liveness | New 100,000,000-iteration ceiling; observes a delivered tick without sleeping; failure is fatal before storage submissions. |
| PS/2 | Input/output waits have 100,000 iterations; stale input draining has 256 reads; unavailable keyboard permits USB fallback. |
| NVMe controller readiness | CAP-derived tick deadline plus 1,000,000 attempts; fatal status and timeout reject the controller. |
| AHCI transition/ownership/reset | Tick deadline plus 1,000,000 attempts; COMRESET assertion also has a 1,000,000-attempt bound and fails when its required timer interval does not advance. |
| VirtIO reset | 100 ticks plus 1,000,000 attempts; failed reset prevents unsafe DMA release. |
| xHCI ownership, halt, reset, CNR, run | Tick deadlines plus 100,000,000 attempts; command/transfer waits also have an independent iteration ceiling. Failed ownership is quarantined. |
| xHCI port/hub discovery | Bounded port/capability walks and finite reset retries; unsupported devices are rejected and other discovery continues. |
| NVMe/AHCI/VirtIO submitted commands | Existing delivered-tick deadlines, timer callbacks, IRQ-only completion, atomic predicate/block/wake, offline state, and DMA quarantine are preserved. Initialization now establishes actual timer delivery first. |

Finite table, port, BAR, capability, namespace, PCI bus, and configuration-descriptor walks are bounded by validated lengths or explicit capacities. Long-lived scheduler and USB workers are service loops, not boot readiness polling loops.

PCI enumeration uses segment-local visited buses and a finite queue. Capability traversal bounds, MSI/MSI-X/INTx selection, ACPI routing rejection, IRQ ownership, and page-crossing MSI-X handling remain in the existing implementation. BAR parsing distinguishes I/O, 32-bit memory, and 64-bit memory BARs and rejects a truncated 64-bit pair. BAR mappings validate arithmetic, physical address width, alignment, and overlap with non-reserved memory, and use uncached device pages with rollback. These mechanisms were audited and tested, not rewritten without evidence.

The new checkpoints do not repair hardware routing by assuming a fixed IRQ number. No polling fallback silently replaces required production storage IRQ delivery.

## Storage and DMA safety

No new storage write path, authorization bypass, device identity rule, durability policy, or physical write test was introduced. Root durability generations, outstanding-write accounting, dirty-device fail-closed behavior, synchronization barriers, uncertain-write state, and DMA quarantine remain unchanged. Unsafe DMA is not freed to make optional initialization appear successful. Critical invariants still panic.

The boot matrix attaches boot media read-only. NVMe fixtures are read-only. QEMU rejects an AHCI `ide-hd` backed by a read-only node, so that fixture uses a disposable snapshot of a freshly created sparse zero-filled image. All cases assert zero guest write bytes, write operations, and flush operations through QMP. ISO/USB hashes are compared before and after the matrix. No physical disks are attached to the harness.

The preserved Phase 7D image is `build/physical-phase7d-acceptance-20261010-120609/seyrix-phase7d-acceptance-uefi.img`. Its SHA-256 must remain `34E522796C402938D61CD81AB985BAD5EDFF15C93B81B4B1F7289A6D34459566`. Historical suites are invoked with cleanup disabled where necessary so the retained acceptance directory is not deleted. Its copied source and manifests are not rebuilt by this phase.

## Automated verification and repeatable harness

Run the focused production/fault matrix:

```powershell
.\tests\Phase7F.ps1 -Iterations 2
```

Run historical regression coverage without deleting physical acceptance evidence:

```powershell
.\tests\Phase7FRegression.ps1
```

Run the focused matrix after historical suites to restore the production ISO and IMG from the same final kernel and initramfs. Historical tests intentionally build several incompatible diagnostic variants during execution.

The matrix covers BIOS 64/128/256/512 MiB; UEFI 128/256/512 MiB; NVMe and AHCI absence, separate presence, and combined presence; xHCI plus keyboard; UEFI boot from the actual packaged IMG; and packaged IMG boot with COM1 absent. Every serial case requires both the actual user-space prompt and shell stdin checkpoint, then submits `power status` and waits for its diagnostic result. No-COM1 cases inspect ELF-resolved RAM evidence and require a visible screen change after keyboard input. QMP block statistics must show no write or flush activity.

Fault builds inject missing framebuffer, malformed xHCI BAR, reset timeout, controller-not-ready timeout, invalid capabilities, command error, and dropped completion. They must emit the expected failure diagnostic and still accept shell input through the surviving keyboard path. Synthetic QEMU input selects its last attached keyboard; fault cases remove the failed emulated USB keyboard after discovery so `power status` exercises PS/2 fallback instead of being sent to rejected hardware.

Results are machine-readable under `build/verification/phase7f`, including per-run serial logs, QEMU logs, RAM summaries, screenshots, block statistics, and exact successful/failed counts. The iteration count applies to each matrix case. Historical results are written incrementally to `historical-results.json`; failure of one suite does not suppress independent later suites.

The historical clean-directory deletion step is deliberately not executed: `scripts/Clean.ps1` deletes the entire build directory, including the preserved Phase 7D acceptance image. `-SkipClean` propagates through the Phase 0–6B1 chain. Ordinary builds still remove their temporary objects and ordinary stale deliverables and compile all sources afresh. No claim is made that the destructive cleanup wrapper itself was tested.

Final automated results: **PASS for the applicable automated coverage**, assembled from the initial historical run and explicit recovery runs. The initial complete-wrapper invocation failed at Phase 5C and Phase 7A; its failure records are retained unchanged rather than relabeled as passes. This is composite coverage, not a claim that the original full wrapper exited successfully.

| Coverage | Result and evidence |
|---|---|
| Phase 0�5B | PASS in `historical-console.log`, including supported RAM sizes, foundations, panic/isolation, scheduler, userspace, VFS/syscalls and ownership stress. These already successful suites were not repeated after the TTY-only renderer fix. |
| Phase 5C, 6A, 6B1 | PASS in `console-recovery.log` and `console-recovery-results.json`: exact pixels, keyboard-driven shell, no COM1, USB faults and DMA recovery, supported BIOS/UEFI IRQ modes, USB 1, packaged IMG, dual controller, PS/2, polling fixture, live firmware/IOAPIC proof and no VGA. |
| Phase 6B2 | PASS initially and again within the storage recovery wrapper: PCI backends, capabilities, routing/mapping and runtime safety. |
| Phase 6B3 | PASS: live ACPI/IOAPIC PCI INTx, direct/link/bridge/shared routes, malformed/conflicting/missing-route rejection, MSI/MSI-X preference. |
| Phase 6B4 | PASS: bounded supported hub/hotplug/multiple-keyboard/two-controller ownership and negative fixtures. |
| Phase 7A�7D | PASS full `Phase7D.ps1` recovery invocation, exit 0: NVMe, FAT32/VFS, AHCI, USB storage, VirtIO, BIOS/UEFI, sector sizes, message/INTx interrupts, fault rejection, exact teardown, four writable backends and all restoration SHA-256 hashes. See `storage-recovery-final.log` and `storage-recovery-results.json`. |
| Phase 7E | PASS: power synchronization/FADT host cases; emulated BIOS/UEFI RESET/SHUTDOWN events, refusal behavior and clean writable-device inventory. No physical power operations. |
| Native safety fixtures | PASS: serial delayed/absent/stuck/disappearing UART; framebuffer layout (66 cases), console, PCI, NVMe/AHCI/VirtIO faults/no retry/quarantine, NVMe test-only retirement, FAT32 (42 cases), power synchronization, physical authorization/ownership fences. |
| Final production matrix | **20 successful, 0 failed**: two iterations of ten cases; BIOS 64/128/256/512 MiB, UEFI 128/256/512 MiB, absent/separate/combined storage and USB, actual packaged UEFI IMG with/without COM1. Every case reached actual shell stdin readiness and verified keyboard input. |
| Final injected faults | **7 successful, 0 failed**: missing framebuffer plus six xHCI failures, each preserving shell input. |
| Final artifacts | PASS: static kernel/user ELF checks, all 13 initramfs entries, actual ISO extraction SHA-256 equality, USB GPT/FAT32/boot-file equality and corruption controls, packaged IMG UEFI boots, zero guest write/flush counters and unchanged boot-media hashes. |

The final Phase 7F matrix therefore records **27 successful, 0 failed boots**, excluding archived prototype attempts and historical-suite cases. Detailed final boot counts are in `production/results.json` and each fault directory's `results.json`; `final-results.json` joins the final matrix, composite historical coverage and hashes. The preserved physical acceptance IMG still matches its original SHA-256.

Not executed by the automated work: the destructive clean-directory wrapper, UEFI 64 MiB kernel acceptance (documented pre-kernel limitation), and physical testing. Supported historical tests were run through the coverage above. Physical boot acceptance is recorded separately from the user's confirmation; no unexecuted automated target is marked passed.

Preserved debugging evidence must not be confused with final acceptance statistics. The initial harness reported 12 successful and 8 failed launches because QEMU rejected read-only AHCI nodes before kernel execution. A later harness attempt reached shell but failed input verification because QEMU selected the deliberately failed USB keyboard. Another in-flight attempt compared an earlier kernel with the newly extended checkpoint requirement. These harness failures were preserved and corrected; they do not establish a physical kernel defect.

## Limitations

- The intermittent blank screen did not recur during the 20-cycle physical acceptance sequence, but its historical root cause remains unresolved.
- RAM evidence does not survive a reset. Photograph framebuffer diagnostics or capture serial output before restarting a failed machine.
- Kernel checkpoints cannot observe a failure before Limine enters the kernel. A powered monitor/keyboard does not prove kernel handoff.
- Serial-only shell proof is unavailable with COM1 absent; the harness instead combines RAM readiness with framebuffer/input evidence.
- Delivered ticks remain the production scheduler/storage timeout source. Catastrophic loss of timer delivery after initial liveness is a critical system failure; no independent NMI watchdog is introduced by this phase. Iteration ceilings on hardware register polling do not provide wall-clock timing guarantees on all CPUs.
- Optional controller discovery completion does not imply every attached device or keyboard was accepted. Read the accompanying driver failure and quarantine diagnostics.
- UEFI 64 MiB remains outside the supported UEFI test set because existing historical tests document a pre-kernel firmware/bootloader limitation.
- No new UEFI runtime services, writeback subsystem, filesystem feature, GUI, swap, package manager, or unrelated architecture refactoring is included.

## Manual physical acceptance procedure

### Recorded acceptance result

The user confirmed the following physical result after the automated candidate was produced:

- 20 consecutive successful boots: **PASS**.
- 10 cold boots: **PASS**.
- 10 warm boots: **PASS**.
- Intermittent black screens during the sequence: none observed.
- Physical reboot and shutdown: previously confirmed in Phase 7E.

No individual cycle logs, screenshots, checkpoint captures, keyboard checks, `power status` output, or Phase 7F per-cycle reboot/shutdown confirmations were supplied. Those items remain unverified and are not inferred from the successful boot count.

### Procedure used as the acceptance specification

Use the final production IMG and its recorded hash. Preserve the Phase 7D acceptance image separately. Do not enable acceptance/write modes or perform physical storage tests. Record the machine, firmware version/settings, USB port, device topology, RAM size, image hash, and whether serial capture is available.

Prepare a log with cycle number, cold/warm classification, time, last checkpoint, shell prompt, keyboard result, power status, storage messages, reboot/shutdown result, and evidence filename.

1. Complete 20 consecutive successful cycles. Alternate ten cold starts and ten warm reboot returns. For a cold cycle, shut down manually through the shell after the preceding successful cycle, confirm power-off, and start using the chassis button. Never automate these power operations.
2. On every cycle, wait for the welcome and `$ ` prompt. Type `power status` using the physical keyboard and record the complete report. Confirm input is responsive, initialization waits terminate, and no unrequested storage writes or synchronization operations appear. Preserve any storage/USB rejection or quarantine diagnostic even if the shell is usable.
3. For each warm cycle, run `reboot` manually after recording status. Confirm the machine visibly resets and returns to the shell. For each cold-cycle preparation, run `shutdown` manually and confirm power actually turns off. All cycles must demonstrate functional keyboard input, `power status`, and the applicable reboot/shutdown action.
4. A blank screen, indefinite initialization wait, unusable keyboard, unexpected write, or failed power operation fails the sequence. Photograph the screen and record the exact serial transcript if available before resetting. Record `BOOT NN EN LAST NN` and decode it using the stage/event tables. If no kernel checkpoint is visible, record that absence; do not infer the failing subsystem.
5. Stop the sequence after a failure. Preserve image hash, cycle type, USB topology, firmware state, and evidence. Investigate before resuming. A corrected candidate starts a new 20-cycle consecutive sequence; earlier successes do not count toward the new sequence.
6. Report the 20-cycle log and explicit human confirmation of reset/power-off behavior. Only that confirmation can complete physical Phase 7F acceptance.

Automated QEMU power tests apply only to emulated machines. This task does not initiate physical reboot or shutdown.

## Final build artifacts

The ISO and IMG use the same final `seyrix-kernel.elf` and `initramfs.sxr`. USB validation checks the protective MBR, primary/backup GPT headers and arrays/CRCs, ESP type, FAT32 geometry/mirrors/allocation, removable-media EFI loader, configuration, and exact packaged kernel/initramfs bytes. The actual IMG must then reach shell readiness through UEFI xHCI removable-media boot with checkpoint evidence.

| Artifact | SHA-256 |
|---|---|
| `build/seyrix.iso` | `615420ADA5F9FC796B67E9FC0569E40FA949110AEADD08C203EF18EBA2279E0D` |
| `build/seyrix-usb.img` | `8BDB5181CF68D020B992FDD2B13515A32E530DEF3D47247A5A694A3325A263D6` |
| `build/seyrix-kernel.elf` | `C3B9EF93B90887B0CD6207E9BF816A3A4BF9621525A8FD5874E06A7D595BBC01` |
| `build/initramfs.sxr` | `4DB09ECF3DDB93024B3C63AE0D0260667CD6803CA4BC45B1D608A5B4281FB0A6` |

Machine-readable hashes: `build/verification/phase7f/final-artifact-sha256.json`. Both actual packaged media contain the exact final kernel and initramfs above. The production matrix itself records and verifies the same ISO/IMG hashes.

Implementation and automated artifact work passed, and the user-confirmed 20-cycle physical boot acceptance passed. The intermittent blank-screen cause remains unresolved. Keyboard, `power status`, and per-cycle power-operation checks remain unverified because they were not explicitly included in the supplied physical results.
