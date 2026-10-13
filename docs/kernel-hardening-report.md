# Seyrix kernel hardening engineering report

Date: October 13, 2026. Branch: `fix/kernel-hardening`. Audit baseline: `6e64b31f6513cefe58fdf44b1997efe609b15daa`.

This report records implementation commit `b015a2b993dc840e12b3dd93f444ca6e0214d2ba`; its line references and execution record are historical. See [kernel-hardening-final-review.md](kernel-hardening-final-review.md) for the final review and expanded regression coverage.

This change repairs F01–F12 and the S01 interrupt-state contract issue from the requested audit, preserving the existing single-CPU scheduler, worker-based filesystem I/O and general-register-only ABI. F03 is resolved by explicitly preventing unsupported extended-state instructions rather than introducing an untested context-switch redesign. No physical hardware verification was performed. No physical disks, raw host devices, destructive storage commands, merge or push were used.

## WSL2 supplemental verification — October 13, 2026

The POSIX-only gap recorded in the Windows section below is now closed for
checkout `e77e53212c837599fd192903c5d04aff86dae608`. The unchanged supported
`tests/HardeningHost.ps1` runner passed in the existing Ubuntu WSL2 instance:
five native fixture programs and one ACPI GCC UBSan program, all exit 0, with
no UBSan diagnostics. Dependencies were installed after explicit authorization.
See [kernel-hardening-wsl2-verification.md](kernel-hardening-wsl2-verification.md)
for commands, versions, failures resolved and individual results. Historical
Windows/QEMU results and their manifests remain unchanged. **NOT READY TO MERGE:**
physical acceptance and required human review remain outstanding. FPU/SIMD
context switching remains explicitly deferred.

## Windows final verification and merge handoff — October 13, 2026

This section supersedes the historical merge recommendation. **NOT READY TO
MERGE: physical acceptance, the POSIX-only fixture gap and required human review
remain outstanding.** FPU/SIMD context switching remains explicitly deferred.

The actual checkout started at `b44de00b6c29193e8e2773d290a4d520b93a247a`,
on `fix/kernel-hardening`, with 18 uncommitted cleanup changes. The user explicitly
requested including and verifying those changes. GitHub [PR #1](https://github.com/Andrew281003/Seyrix/pull/1)
was already merged; remote `main` was `9dc5c2cdc3009cb7fda3a4c3203382621381a3db`
and contained the complete hardening implementation. Local `main` was still
`6e64b31`. This handoff therefore prepares a follow-up PR against GitHub main;
it does not perform the original merge or change local main. The final published
commit and PR status belong to the live GitHub handoff, not a predicted SHA here.

### Source review

The production repairs and supporting entry, page-table, context-switch,
usercopy, VFS worker, cancellation, power and boot paths were inspected directly.
No kernel runtime source or kernel interface was modified in this follow-up.
No new critical/high defect was established in this bounded review; finite tests
and analyzer silence do not prove absence of other defects. This was a direct
engineering review, not a service-backed repository-wide security scan.

| Boundary | Source-backed reasoning and remaining qualification |
|---|---|
| Syscall entry/return | The 152-byte C frame plus 40-byte IRET frame fit the 192-byte reservation. C-call alignment, saved offsets, canonical returns and flag handling were traced through assembly and dispatch. FMASK/CLD clear kernel-entry AC/DF/TF/IF as intended. |
| Authority | New/reused process slots clear grants. The trusted shell receives administration; ordinary spawn inherits GRAPHICS only. Gates precede administrative copies/work. Isolated SXFS grants bind to an exact immutable initramfs vnode. |
| Memory/isolation | PMM guards preserve local interrupt state. ELF publication/rollback guards cover metadata mutation, while blocking reads use the existing IF-enabled I/O path. Usercopy validates the full span before copying; private user tables enforce user permissions, NX and W^X. Active address spaces cannot be reaped. |
| Lifecycle/ownership | Startup rollback removes only the last owned stack mapping under IF clear. Waiter ownership is claimed before sleep and retained through reaping. I/O references prevent cancellation/reaping of a blocked caller's request stack until the worker completes. |
| Interrupts/scheduling | Caller guards, IRQ frames, CR3/RSP0 updates, blocking SWAPGS and GPR switching were traced. These are single-CPU contracts; local IRQ masking supplies no SMP or NMI synchronization guarantee. |
| Firmware/power | GAS shifts and package reads are bounded before use; malformed inputs fail closed. Power transitions use an IF-enabled worker and retain conservative synchronization/quiescence refusal. Static `_S5_` searching does not evaluate AML namespaces. |
| Storage/DMA | DMA32 allocations select complete eligible frames below 4 GiB, zero them before publication and retain controller ownership. Existing timeout/quarantine paths require confirmed DMA inactivity before release. Real controller coherency/timing and malicious-device isolation were not established. |
| Boot/failure handling | Loader metadata/module validation and initialization order were checked with missing/malformed-response and fault boots. Fatal initialization errors remain fail-stop; recoverable framebuffer/device failures use existing reporting/fallback paths. |

An additional **unverified boot-state assumption** remains: `vmm_init` masks
specific inherited CR4 features rather than defining a complete feature allowlist.
The kernel requests Limine base revision 3; the [current protocol](https://github.com/Limine-Bootloader/limine-protocol/blob/trunk/PROTOCOL.md#machine-state-at-entry)
adds a broader control-register clearing guarantee at revision 5. Tested BIOS
register evidence shows CR4 `0x20`. Feature state outside the F03 masks, including
protection-key state if enabled by a different handoff, has no demonstrated
context contract here. This is a conditional compatibility/security risk, with
no regression reproduced in the supported pinned-loader configurations. No
speculative CPU-policy change was made. Review altered boot contracts separately.

### Bugs found and fixed in this follow-up

1. Phase8G's cleanup `finally` deleted recovery backups even when restoration
   threw. It now releases backups only after all restores and hash checks succeed.
   Injected restoration failure retains the exact original evidence; success
   restores it and releases the temporary backup.
2. Phase8D reference-only inventory created an empty snapshot directory, making a
   later `-SnapshotPriorEvidence` request skip the copy. Reference mode now leaves
   no snapshot sentinel. Reference-then-snapshot proof passed for Phase8C–8F.
3. Historical Markdown/JSON recommendations said READY TO MERGE despite pending
   physical acceptance. They now require verification and review, and distinguish
   historical Linux execution from the current Windows run.

The included cleanup changes make deletion opt-in, document its allowlist,
discard successful ISO staging, reduce duplicate historical payload copies and
remove two obsolete Aero demo placeholders. No apply-mode cleanup was executed.
The temporary local proof scripts and raw logs remain ignored under `build/`.

Files in this follow-up (23 paths):

- `.gitignore`; `scripts/Clean.ps1`, `scripts/Clean-Build.ps1`, `scripts/New-Image.ps1`;
  `tests/Phase5A.ps1` and `tests/Phase8C.ps1` through `tests/Phase8G.ps1`.
- `docs/build.md`, `docs/repository-cleanup-report.md`, `docs/phase8c-report.md`
  through `docs/phase8f-report.md`; `docs/kernel-hardening-report.md`,
  `docs/kernel-hardening-final-review.md`, `docs/kernel-hardening-final-results.json`,
  `docs/kernel-hardening-windows-results.json`, `docs/kernel-hardening-physical-checklist.md`.
- Deleted `seyrix_aero_demos/README.md` and `seyrix_aero_demos/index.html`.

### Actual fresh test matrix

| Check | Status | Execution and scope |
|---|---|---|
| Host suite entrypoints | PASS: 32/33; FAIL: one platform guard | `Hardening.ps1 -Qemu`: all Windows-supported suites passed; nativehello preparation also passed. Overall runner exit 1 is retained. |
| HardeningHost native fixtures and GCC UBSan | NOT RUN | The existing POSIX-only guard throws on Windows before fixture execution. Historical Linux 33/33 and sanitizer results above are retained separately, not reported as a fresh Windows pass. |
| Complete Phase0–5C | PASS | `Phase5C.ps1 -SkipClean`, exit 0: all inherited fault, panic, memory, timer, unrouted-vector and negative controls; BIOS 64/128/256 MiB; scheduler/process/file lifecycle; serial and COM1-absent framebuffer shell checks. |
| Expanded hardening regression | PASS | `hardening_qemu.py --regression`: BIOS 64/128/256 MiB and UEFI 128 MiB, CPU max; eleven extended-state probes, stack rollback, cancelled worker and existing lifecycle checks. |
| Ordinary hardening/privilege tests | PASS | Same BIOS RAM matrix and UEFI 128 MiB; real CF/DF/AC/IF, SYSRET/IRET, administrative denial, hello/filetest/status/firmware-refusal checks. |
| Native IPC and lifecycle | PASS | `Phase8G.ps1 -Qemu -SkipRegression -EvidenceName phase8g-final`: native IPC and lifecycle at 64/128/256 MiB. Its summary deliberately remains `IPC_PASS_REGRESSIONS_PENDING`; the optional companion matrix was not claimed executed. |
| SXFS persistence/recovery/protection | PASS | `Phase8C.ps1 -SkipRegression`: distinct guests, geometry/identity refusals, protected image hashes, live interruption stages 1–3, recovery and ordinary-image write/format/mount refusal. Writes used disposable regular-file fixtures only. |
| Storage read-only | PASS | `StorageQemu.ps1`: BIOS/UEFI × 512/4096-byte sectors; GPT/PRP/partition stress, quiescence/release and unchanged backing-image hashes. |
| USB keyboard | PASS | `UsbKeyboard.ps1`: INTx, MSI and MSI-X BIOS; Both under UEFI; USB-only input with no emulated i8042 and exact PMM recovery. |
| USB negative cases | PASS | `UsbNegative.ps1`: Bar, Reset, Cnr, Capability, CommandError and CompletionTimeout; bounded failure, DMA accounting/quarantine and surviving shell. |
| ACPI/power | PASS | `Phase7E.ps1 -SkipBuild`: host malformed-input/refusal contracts, BIOS/UEFI status, actual QMP RESET/SHUTDOWN events, firmware-request refusal and clean four-backend inventory. These are virtual power events. |
| Clean builds, default deliverables | PASS | Fresh ordinary/regression/isolated kernels compiled every source with strict warnings. `Regression.ps1 -Mode Normal` validated BIOS CD and UEFI raw USB, ELF/archive/image contents and idle IF. Default ISO/USB restored after optional hardening images. |
| Static analyzer | PASS | All 13 changed kernel C files, default production macros, Clang analyzer exit 0 and no diagnostics. Assembly was reviewed and exercised separately. |
| Cleanup/evidence proof | PASS | All modified PowerShell scripts parse, `Clean.ps1 -Full` dry run, restoration fault injection, Phase8C–8F inventory/snapshot proofs and `git diff --check`. Apply-mode deletion was not tested or run. |
| Physical boot/input/storage/power | NOT RUN | No hardware evidence supplied. [Non-destructive acceptance checklist](kernel-hardening-physical-checklist.md) records each pending check. |
| FPU/SIMD context switching | NOT RUN / DEFERRED | Access denial is tested; save/restore, feature sizing and cross-process extended-state support are not implemented. |

Fresh host evidence: `build/verification/kernel-hardening-20261013-204737/results.json`.
Full chain: `build/verification/final-phase5c.log`. Further runner: twenty recorded
steps all exit 0 in `build/verification/final-windows/runner-results.json`, plus
the eight separate hardening boot result JSONs. Raw source, command, serial,
register and image evidence remains under `build/verification/`; the compact
[Windows evidence manifest](kernel-hardening-windows-results.json) records results
and hashes without committing generated media.

Preliminary sandbox runs failed to execute the installed compiler and access
GitHub; the same commands succeeded with authorized execution/network access.
The POSIX guard remains an unsupported-host limitation. A local fault-proof
fixture initially shadowed its original-path variable through PowerShell dynamic
scope; using a script-scoped path corrected that fixture. No production assertion
was weakened, and no kernel fix was inferred from these setup failures.

### Remaining risks and controlled merge gate

Physical CPU/firmware/controller behavior, DMA32/coherency, timeout/quiescence
timing and real power transitions remain unverified. IRQ-off scan latency is not
exhaustively bounded. SMP, full AML interpretation and extended CPU-state support
remain unsupported/deferred. The full historical optional graphics/latency/USB
topology matrix and service-backed security scan were not rerun. Source changes
are limited to the explicitly included cleanup/harness/documentation scope;
neither kernel interfaces nor test assertions were weakened.
Cleanup CLI compatibility requires review: the former `Clean-Build.ps1 -DryRun`
and `-IncludeAcceptanceEvidence` switches are replaced by the documented
`-Full`/`-Apply` flow. No repository caller using those old switches was found.

Publish this follow-up as a **draft**. Require the missing POSIX fixtures,
non-destructive hardware evidence and human review before a controlled merge.
The next milestone is platform acceptance and closing these verification gaps,
with FPU/SIMD and new desktop/GUI work still deferred. No merge was performed by
this verification session, and no physical disk was written.

## Historical repairs and evidence

Line numbers below refer to the implementation in this branch. Confidence describes the source-level repair; runtime coverage is stated separately. Original defects were established by static evidence; S01's contract violation was established without reproducing a corrupting race.

| Finding | Repair and source location | Regression evidence | Confidence / verification |
|---|---|---|---|
| F01: syscall IRET overflow | `kernel/arch/x86_64/syscall.S:11` reserves 192 bytes, including the 152-byte saved syscall frame and five IRET words at offsets 152–184. `kernel/include/seyrix/syscall.h:5` asserts the frame ABI size at compile time. | Native Ring3 carry-set syscall forces the IRET fallback; carry-clear syscall covers SYSRET. Ordinary QEMU boots at 64/128/256 MiB run both. | High; static layout, full builds and QEMU return paths verified. No physical execution claim. |
| F05: user DF enters kernel | `kernel/arch/x86_64/syscall.c:18` clears AC/DF/TF/IF through FMASK; `kernel/arch/x86_64/syscall.S:12` executes CLD before C. `kernel/syscall/syscall.c:226` checks live AC/DF, leaving saved user flags intact. | Native STD/syscall captures restored user DF, then clears it before C; live kernel-entry invariant checks cleanliness. CF remains intact for IRET. | High; static mask and native QEMU syscall probes. |
| F02: terminal access implies administration | `kernel/include/seyrix/process.h:21` defines POWER, MOUNT, FS_ADMIN, DIAGNOSTICS and GRAPHICS capabilities. `kernel/core/main.c:298` explicitly grants the initial trusted shell; new processes start with no capabilities. `kernel/syscall/process_syscalls.c:62` inherits GRAPHICS only for ordinary children. `kernel/syscall/syscall.c:49,96,143,158,165` gates administrative operations; `kernel/drivers/graphics.c:159` gates graphics ownership independently of stdio. | Host tests deny privileged calls without side effects, distinguish stdio from graphics permission and check slot reuse. Native child with terminal access is denied storage, mount, diagnostic benchmark, power and filesystem control. | High; source, host and QEMU denial verified. |
| F03: unsaved extended CPU state | `kernel/arch/x86_64/paging.c:287` clears OSFXSR/OSXMMEXCPT/OSXSAVE; `:299` sets CR0.EM/TS before users run. Kernel and shipped applications already use `-mgeneral-regs-only`. | Real Ring3 x87, MMX, SSE and AVX probes fault locally (#NM/#UD) with exact process/frame recovery during regression QEMU boots. | High for enforced restriction. Floating-point/SIMD support has **not** been implemented or verified. |
| F04: power operations in syscall interrupt context | `kernel/syscall/syscall.c:151` runs power work through existing `vfs_io` in every configuration, with an IF-enabled worker invariant. The request remains pinned while the caller waits; existing cancellation/OOM cleanup is retained. | Host production syscall + I/O worker fixtures check worker IF enabled, caller IF restored, denied-call inactivity, OOM and cancellation ownership. BIOS/UEFI QEMU validates status, reboot and shutdown events. | High; host context checks and QEMU power execution. |
| F06: incorrect extended PM1 presence check | `kernel/firmware/acpi.c:59` and `:60` test GAS addresses at FADT offsets 176/188 instead of header bytes at 172/184. | ACPI tests cover legacy fallback, zero extended addresses and extended override. | High; host fixture verification. |
| F07: S5 package reads beyond declared package | `kernel/firmware/acpi.c:74` bounds integer parsing to the declared package, rejects reserved package-length bits, validates supported static trailing elements and requires exact consumption. Rejection leaves outputs unchanged. | Host cases include valid encodings, truncated/multi-byte lengths, values outside the declared package and reserved bits; GCC UBSan passes. | High for package-bound defect. General AML namespace interpretation remains outside scope. |
| F08: invalid GAS shift | `kernel/firmware/acpi.c:30,41` reject access values greater than 3 before computing the shift. | Both GAS paths tested for every invalid value 4–255, plus valid widths; UBSan passes. | High; exhaustive invalid-access host cases. |
| F09: DMA32 allocation rejects usable low RAM | `kernel/drivers/usb/xhci.c:108` allocates directly below 4 GiB for controllers without 64-bit DMA using `pmm_alloc_pages_below`. | Host fixture sets allocation cursor above 4 GiB while low frames remain and verifies selected address, zeroing, release, OOM and bounds. | High; production allocator/driver host test. A physical DMA32 controller was not tested. |
| F10: failed startup leaks user-stack ownership | `kernel/process/process.c:80` introduces last-stack rollback, including mapping removal, frame release and counter restoration. `kernel/scheduler/scheduler.c:338` invokes it when startup validation or thread allocation fails. | Host invalid-startup and full-thread-pool failure/retry tests; repeated native startup failures exceed the previous stack-slot limit, preserve PMM counts and permit a subsequent valid thread. | High; host and regression QEMU resource recovery. |
| F11: diagnostic null dereference | `kernel/process/process.c:122` rejects missing frame/process before diagnostic dereferences. | Host panic-capture tests exercise both null inputs and verify the intended diagnostic. | High; source and host panic-path verification. |
| F12: waiter ownership overwrite | `kernel/process/process.c:394` claims a single waiter; competing threads receive BUSY, including after termination but before the owner reaps. Ownership survives sleep until reaping. | Host nested competing waiter and already-dead claimed-child cases verify BUSY and single reaping. Existing process lifecycle QEMU tests pass. | High; host competing-ownership scenarios; no SMP race claim. |
| S01: PMM interrupt-state contract | `kernel/memory/pmm.c:132` and following public wrappers preserve caller flags and serialize allocator state against local interrupts. `kernel/include/seyrix/pmm.h:6` documents boot initialization and UP scope. `kernel/process/elf.c:20,94` guards page-table publication/rollback narrowly, without masking filesystem reads. | Real PMM host test covers callers entering with IF clear/set, allocation/free/count paths and failures. ELF host mocks require IF clear for VMM mutation; all 44 ELF cases pass. Regression process accounting remains exact. | High for contract repair; original memory corruption was suspected, not reproduced. Local interrupt masking is not an SMP lock. |

Administrative capabilities cannot be assigned by user code through this patch. Ordinary spawn does not inherit POWER/MOUNT/FS_ADMIN/DIAGNOSTICS. Existing isolated SXFS Phase8A/B/C regression builds explicitly allow the immutable initramfs `/bin/sxfstest` node to receive its parent's MOUNT/FS_ADMIN subset (`kernel/fs/initramfs.c:60`); pointer identity is checked against the trusted bootstrap vnode, not merely a user-supplied pathname. This test-only grant is absent from normal builds. Filesystem create/write/remove operations retain their existing file-level rules; FS_CONTROL administration is separately gated.

## Regression assets and reproducibility

`tests/hardening_process_host.c` uses production process/scheduler implementations with bounded hardware mocks. `tests/hardening_allocator_host.c` uses production PMM and xHCI code. `tests/hardening_power_host.c` uses production syscall and filesystem I/O code with a controlled worker. These are native POSIX executables, orchestrated by `tests/HardeningHost.ps1`; they are not booted kernel substitutes. `tests/acpi_host.c`, `tests/elf_host.c` and `tests/graphics_host.c` add or strengthen targeted cases. `userland/apps/hardening/main.c` exercises real syscall assembly through an optional test initramfs. `tests/hardening_qemu.py` records QEMU arguments, serial output and JSON results.

`tests/Hardening.ps1` runs all 33 existing/new host entrypoints. Optional `-Qemu` builds regression and ordinary images and runs each at 64/128/256 MiB. Preparation failures stop dependent boot checks. Existing Windows DLL test behavior is retained; POSIX compilation adaptations in `scripts/Common.ps1` let the available Linux environment run the host suites. The new native executable hardening harness requires POSIX. Partition preflight now honors the configured Python interpreter; smoke tests only request a hidden window on Windows.

Example commands in this environment:

```sh
source /workspace/setup/activate.sh
pwsh -NoProfile -File tests/Hardening.ps1
pwsh -NoProfile -File tests/Hardening.ps1 -Qemu
pwsh -NoProfile -File scripts/Build.ps1 -BootCheckpoint 0
pwsh -NoProfile -File scripts/New-Image.ps1
pwsh -NoProfile -File tests/Inspect-Elf.ps1
pwsh -NoProfile -File tests/Inspect-Initramfs.ps1
pwsh -NoProfile -File tests/Smoke.ps1 -Production
```

Local QEMU monitor sockets require the execution sandbox's network allowance. No external service is needed. The complete combined `-Qemu` command was not rerun after the separate constituent build/boot checks; the individual tests below were executed directly. Build artifacts and raw logs are ignored, not committed.

## Executed checks

- **33/33 host suite entrypoints passed** in the final complete run, recorded in `build/verification/kernel-hardening-20261013-110049/results.json`; an additional nativehello preparation build also passed. Suites: Acpi, Pci, Routing, SharedIntx, DmaHost, StorageHost, AhciHost, NvmeHost, NvmeDiagnosticHost, VirtioHost, SerialBootHost, ConsoleHost, FramebufferLayout, UsbTopology, Fat32Host, SnapshotFsHost, SxfsVfsHost, SxfsV2Host, SxfsV3Host, SxfsV3VfsHost, PowerSyncHost, PhysicalBlockHost, PhysicalAcceptanceHost, AhciAcceptanceHost, PartitionPreflightHost, Phase8EHost, Phase8FHost, Phase8FOptimizationHost, Phase8GHost, HardeningHost, PhysicalOwnershipFence, PhysicalAcceptanceFence and Phase7E (host portion). Suites named Physical exercise mocks and refusal fences only.
- Additional `SxfsVfsHost -Phase8B` passed. ACPI malformed-input cases passed GCC UBSan. A separate read-only patch reviewer independently compiled and ran all three new native fixtures successfully.
- Complete ordinary, regression and isolated Phase8A/8B/8C kernels compiled and linked successfully. A final ordinary kernel/image build restored default artifacts, with all 13 initramfs records inspected. ELF inspection confirms four non-W+X kernel LOAD segments and a separate static user ELF.
- QEMU q35, TCG, one CPU: ordinary hardening/hello/filetest/admin-denial/power-status/firmware-refusal checks passed at **64, 128 and 256 MiB**, CPU `max`. Regression CPU-state fault/stack rollback and existing scheduler/process/IPC/worker tests passed at **64, 128 and 256 MiB**, CPU `max`; the existing regression Smoke also passed at 128 MiB with its default CPU.
- Existing `phase7e_qemu.py` BIOS and UEFI tests passed, including status, reboot/shutdown QMP events and unsupported firmware-request refusal.
- Existing `phase8c_qemu.py` passed distinct-process SXFS persistence, recovery, geometry/identity checks and protected-image hash checks. It used fresh disposable regular-file media under `build/verification/kernel-hardening/sxfs-v3`, never physical disks. Writer/reader guests exercised storage quiescence and isolated fixture grants.
- Final default production Smoke at 128 MiB passed. `git diff --check` passed.

QEMU logs are under `build/verification/kernel-hardening/`; final build/inspection/power logs and the regression snapshot are under `/workspace/work/seyrix-audit/`. These paths identify local evidence, not portable committed artifacts.

## Failed preliminary checks and corrections

Initial checks exposed test-platform/setup issues, which were corrected and rerun: the default sandbox denied the localhost QMP listener (rerun with network allowance); Clang's UBSan runtime was unavailable (GCC UBSan used); PowerShell returned multiple GCC command candidates (select the first executable); the ELF host fixture mapped a page with IF enabled (guarded fixture setup to satisfy the production contract); the new user test initially included an unsupported stdio header (use existing Seyrix libc); and an ordinary QEMU assertion expected the wrong BIOS firmware-refusal message (matched the existing explicit UEFI-required refusal). The first host run had two failing entrypoints; all 33 passed in the final complete run. No security gate was relaxed to satisfy a test. No known final check failure remains.

## Remaining risks and recommended follow-up

1. **Extended CPU state remains intentionally unsupported.** Future support requires per-thread, aligned state buffers; CPUID/XCR0-derived sizing and feature policy; initial-state sanitization; eager save/restore on every relevant switch; fork/exit handling; allocation failure cleanup; and cross-process leakage/preemption tests. Do not enable OSFXSR/OSXSAVE before implementing that contract. This architectural change is deferred, not presented as completed functionality.
2. **SMP remains unsupported.** IRQ save/restore is sufficient for the current single CPU but cannot protect PMM/process/VMM state from a second processor. Introduce an explicit lock-order and per-CPU entry/state model before enabling SMP. Long interrupt-disabled paths were not exhaustively latency-bounded.
3. **ACPI S5 is a limited static AML parser.** Package bounds and GAS defects are fixed, but the code does not evaluate general AML or resolve namespaces semantically. Firmware compatibility beyond tested BIOS/UEFI tables remains unverified; a bounded namespace-aware parser or AML interpreter needs a separate design/review.
4. **No physical hardware assurance.** QEMU cannot establish controller DMA/cache coherency, firmware idiosyncrasies, real interrupt delivery or device timing. Conduct non-destructive boot/power and controller tests on designated hardware after review, without writing physical media.
5. **Authority remains kernel-assigned.** The initial shell is trusted and administrative; ordinary children are intentionally restricted. There is no new user-facing capability delegation ABI. Terminal routing remains existing global behavior; it conveys no administrative authority.
6. **Power failure policy remains conservative.** Unsafe quiescence can halt/refuse instead of proceeding with potentially dirty storage. Host/QEMU success is not proof for every hardware timeout or cancellation timing.
7. **Platform coverage:** Linux host suites and QEMU were run; the new POSIX hardening executable tests were not verified on Windows. Existing Windows-specific harness behavior was preserved but not executed here.

The immediate syscall, authority, CPU-state and power defects are repaired first, followed by ACPI, stack/DMA ownership, waiter diagnostics and the interrupt-state contract. Before expanding features, prioritize the extended-state and SMP contracts above, then broader AML compatibility and dedicated non-destructive hardware validation. Review this branch before merging; no automatic merge was performed.
