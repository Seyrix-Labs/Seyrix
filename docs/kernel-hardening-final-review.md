# Seyrix kernel hardening — final engineering review

Date: October 13, 2026 (Europe/Budapest). Repository: `Andrew281003/Seyrix`. Branch: `fix/kernel-hardening`.

Original audited base: `6e64b31f6513cefe58fdf44b1997efe609b15daa`. Hardening implementation reviewed: `b015a2b993dc840e12b3dd93f444ca6e0214d2ba`. This follow-up adds verification coverage and review documentation; it does not redesign the kernel or change its production capability, allocator, syscall or CPU-state policies.

Current handoff correction: the results below are historical Linux evidence. The Windows follow-up in `kernel-hardening-report.md` governs current readiness. Physical verification and required review remain outstanding. Remote main already contains this implementation through PR #1; this follow-up is not a new merge of the original repairs.

## Executive summary

**Recommendation: PHYSICAL VERIFICATION AND REVIEW REQUIRED**, for the present single-CPU, general-register-only kernel architecture. No unresolved critical or high-severity defect was established in the reviewed repairs. Every F01–F12 repair and S01 was traced through supporting callers, interruption rules, ownership and cleanup paths. Tests support that review; passing tests alone were not used as proof of correctness.

All 33 host suite entrypoints passed in a repeated complete run. Clean complete ordinary, regression and SXFS kernels built. BIOS/UEFI boot, native syscall flags/privilege boundaries, processor-state containment, power transitions, storage synchronization, SXFS persistence/recovery and ordinary-image storage refusal checks passed. Clang's static analyzer reported no diagnostics for the 13 changed kernel C files. No physical hardware verification was performed.

Three coverage improvements arose from the review: reserved AML package-length encodings were missing despite an earlier report claim; spawn authority needed direct entrypoint tests; and extended-state access instructions needed wider containment probes. These are now tested. A native AC-flag syscall test and reusable UEFI hardening boots were also added. A compact committed evidence manifest is in [kernel-hardening-final-results.json](kernel-hardening-final-results.json). No security assertion was removed or weakened.

## Review method and scope

`docs/kernel-hardening-report.md` was read completely. The immutable base/head diff contained 36 changed files; all were reviewed, including tests, build scripts, headers, assembly and documentation. Supporting exception dispatch, IRQ entry, context switching, syscall blocking, VFS I/O, filesystem executable policy, power synchronization/quiescence and page-table operations were inspected where needed. Two independent scoped reviewers examined entry/memory/process behavior and capabilities/firmware/devices respectively; neither identified a concrete critical/high defect. Their conclusions were checked against source and fresh execution evidence.

Trust boundaries considered were Ring3 register/flag/pointer inputs, kernel-issued capability grants, firmware table parsing, executable-file selection, caller/worker request ownership, frame/page-table publication, sole process-wait ownership and storage durability before power transition. Existing `main` was checked remotely and still pointed to the audited base. No applicable AGENTS.md or SECURITY.md was found.

The security-diff skill's referenced preflight/ledger helpers and service-backed scan tools were unavailable in this environment. This report records a direct engineering/security diff review with Clang analysis and execution evidence, not a completed service-backed Codex Security scan. The earlier blocked Phase8H deep-scan document remains historical and is not marked completed by this work.

## Individual finding verification

Paths and line numbers below refer to the final reviewed source. Each confidence statement applies to the bounded repair, not to every possible hardware or concurrency interleaving.

| ID | Verification status and reasoning | Source anchors | Evidence / confidence |
|---|---|---|---|
| **F01** | **Verified repaired.** The saved frame occupies 152 bytes; the five IRET words occupy offsets 152–191. Reserving 192 bytes keeps the highest store below stack_top. The C-call stack stays aligned and saved register offsets remain unchanged. | `kernel/arch/x86_64/syscall.S:11`, `kernel/include/seyrix/syscall.h:5` | Static layout and linked assembly review; native CF-set IRET fallback and CF-clear SYSRET under BIOS/UEFI. High. |
| **F02** | **Verified repaired.** Terminal access does not confer administration. New process slots zero capabilities; only the trusted initial shell receives ALL. Ordinary spawn and SPAWN_IPC inherit GRAPHICS only. Administrative checks precede copies, workers or mutations. Test-only filesystem grants require an exact immutable initramfs vnode and the parent's permitted subset. | `kernel/include/seyrix/process.h:21`, `kernel/core/main.c:298`, `kernel/syscall/process_syscalls.c:62`, `kernel/fs/initramfs.c:60`, `kernel/drivers/graphics.c:159`, `kernel/syscall/syscall.c:49,96,143,158,165` | Direct production/fixture spawn tests, forged-vnode rejection, stdio independence, slot reuse, graphics checks and real unprivileged native syscall denial. High. |
| **F03** | **Verified safely contained; full feature support deferred.** CR0.EM/TS and disabled CR4.OSFXSR/OSXMMEXCPT/OSXSAVE prevent users from accessing shared extended state. User #NM/#UD reaches process-local teardown; kernel/apps retain general-register-only compilation. | `kernel/arch/x86_64/paging.c:287,299`, `kernel/interrupts/exceptions.c:26`, `kernel/process/process.c:254` | Eleven real Ring3 instruction probes under BIOS 64/128/256 MiB and UEFI 128 MiB; exact expected vectors and frame recovery after each. High for restriction; no FPU/SIMD context-switch support claim. |
| **F04** | **Verified repaired.** Every build uses the existing IF-enabled I/O worker for power work. The caller remains IF-clear while blocked; its stack and request arguments are pinned until completion. OOM/cancellation unwind references and busy state. | `kernel/syscall/syscall.c:151,161`, `kernel/fs/io.c:17` | Production syscall/I/O host fixtures plus BIOS/UEFI reboot/shutdown QMP events; SXFS clean-unmount refusal and real controller quiescence on virtual devices. High. |
| **F05** | **Verified repaired.** FMASK clears live AC/DF/TF/IF before kernel C, CLD is explicit, and saved user flags remain available for validated return. The live-entry check rejects dirty AC/DF or enabled interrupts. | `kernel/arch/x86_64/syscall.c:18`, `kernel/arch/x86_64/syscall.S:12`, `kernel/syscall/syscall.c:226` | Native CF, DF, AC and returned IF probes under BIOS/UEFI. TF masking reviewed statically; no explicit single-step TF runtime test. High for mask/entry repair. |
| **F06** | **Verified repaired.** Extended PM1 presence uses the GAS address fields at FADT offsets 176/188, guarded by full field lengths, rather than GAS header bytes. | `kernel/firmware/acpi.c:59,60` | Legacy fallback with zero extended addresses and valid extended override in host tests; BIOS/UEFI power tests. High. |
| **F07** | **Verified repaired for declared package bounds.** All supported integers/trailing elements must fit and exactly consume the package; malformed encodings fail without publishing outputs. Namespace-aware AML evaluation is not claimed. | `kernel/firmware/acpi.c:74`, `tests/acpi_host.c:147` | Truncation/out-of-package tests plus new valid one/two/three-follow-byte lengths and nine reserved-bit combinations; unchanged outputs checked; GCC UBSan. High for bounds. |
| **F08** | **Verified repaired.** Both GAS paths reject access sizes greater than 3 before evaluating a shift. | `kernel/firmware/acpi.c:30,41` | Every invalid access encoding 4–255 tested in both paths; UBSan and analyzer clear. High. |
| **F09** | **Verified repaired statically and with host execution.** DMA32 allocation requests a whole page below 4 GiB rather than choosing high RAM and rejecting it. The controller's dma64 capability determines the bound. | `kernel/drivers/usb/xhci.c:108`, `kernel/memory/pmm.c:115` | Production PMM/xHCI fixture starts cursor above 4 GiB with low RAM available and checks low address, zeroing, OOM and release. Physical DMA32 hardware remains unverified. High for allocation selection. |
| **F10** | **Verified repaired.** Failed startup or thread-slot allocation rolls back the newly owned last stack while interrupts remain masked, unmaps/releases it and restores counters. Success retains ownership. | `kernel/process/process.c:80`, `kernel/scheduler/scheduler.c:324,338` | Host invalid-startup/full-thread-pool failures; repeated Ring3 startup failure/retry with exact PMM/mapping/stack recovery. High. |
| **F11** | **Verified repaired.** Null frame/process rejection occurs before diagnostic dereferences. | `kernel/process/process.c:122` | Separate null-frame and null-process host panic captures verify the intended diagnostic. High; kernel panic itself is not intentionally boot-triggered here. |
| **F12** | **Verified repaired for current UP ownership model.** The first waiter owns the claim through sleep and reaping; competing waiters return BUSY even after child termination. | `kernel/process/process.c:407,408` | Direct competing waiter and already-dead claimed-child host cases; native process/IPC/lifecycle regressions. High; no SMP claim. |
| **S01** | **Verified contract repair.** PMM public allocation/free/bounded-allocation/count APIs preserve entry IF and protect local bitmap/accounting mutations. ELF publication/rollback has short IRQ guards; filesystem reads are outside those guards. | `kernel/memory/pmm.c:132,134,136,138`, `kernel/process/elf.c:20,94`, `kernel/include/seyrix/pmm.h:6` | Production allocator entry-IF and failure tests, guarded VMM host assertions, 44 ELF host cases and exact QEMU cleanup accounting. High for contract; original corrupting race was not reproduced. |

The 11 extended-state probes are FNINIT, MMX PXOR, SSE XORPS, AVX VXORPS, FXSAVE, FXRSTOR, LDMXCSR, STMXCSR, XGETBV, XSAVE and XRSTOR. Memory-operand probes use a mapped, aligned writable user-stack page so absence of a valid operand cannot masquerade as instruction containment. Each probe asserts #NM or #UD as appropriate, not merely any process failure.

## Changes made during final verification

- `tests/acpi_host.c:147`: valid multi-byte package-length forms and all nonzero reserved-bit combinations, with unchanged outputs on rejection. The earlier report's reserved-bit coverage claim was unsupported at `b015a2b`; it is supported by the new fixtures.
- `tests/hardening_capabilities_host.c`: actual `native_syscall` spawn decisions with the actual initramfs identity helper in the isolated build, plus the production build without fixture grants. Covers ordinary/IPC noninheritance, forged vnode, granted and ungranted terminal/nonterminal callers, load failure and thread-allocation cleanup. Filesystem/ELF/hardware operations are bounded mocks; privilege decisions are production code.
- `tests/HardeningHost.ps1`: integrates both production and fixture capability cases without changing the 33 suite entrypoints.
- `kernel/process/process.c:254`: expands the existing regression-only execution path from four to eleven denied-instruction probes. No context-switch policy or ABI redesign.
- `userland/apps/hardening/main.c:20`: real AC-set syscall captures restored AC and IF and clears AC before returning to C. Existing CF/DF/SYSRET and administrative-denial assertions remain.
- `tests/hardening_qemu.py:8`: optional UEFI pflash boot with a copied disposable variable store; firmware code remains read-only. BIOS assertions remain intact and UEFI refusal text is checked explicitly.
- Historical report now identifies its original implementation commit; this final review is the current verification record.

No confirmed production defect requiring a further repair was found. No unrelated feature or large redesign was introduced.

## Exact executed commands and results

Environment: Linux x86-64; Clang/LLD 19.1.7, GCC 14.2.0, QEMU 10.0.13, PowerShell 7.4.13 and Python 3.12.14. Pinned Limine revision was checked by the image scripts. Commands ran from `/workspace/Seyrix` after:

```sh
source /workspace/setup/activate.sh
```

QEMU uses q35, TCG and one CPU. Hardening boots explicitly use CPU `max`; existing power/SXFS runners use their default virtual CPU. Local QMP sockets used the sandbox's network allowance; no external network connection was needed for execution tests.

### Complete host and boot runner

```sh
pwsh -NoProfile -File tests/Hardening.ps1 -Qemu
pwsh -NoProfile -File tests/Hardening.ps1
pwsh -NoProfile -File tests/HardeningHost.ps1
pwsh -NoProfile -File tests/Acpi.ps1
```

**PASS:** the complete `-Qemu` runner had 45 successful steps, including 33 host suites, fresh regression/ordinary kernel builds and six BIOS hardening boots. It replaced the earlier report's unexecuted combined-command limitation. After strengthening tests, the repeated host runner passed all 33 entrypoints again. Results: `build/verification/kernel-hardening-20261013-135223/results.json` and `build/verification/kernel-hardening-20261013-135824/results.json`. Additional targeted host runs and `pwsh -NoProfile -File tests/SxfsVfsHost.ps1 -Phase8B` passed.

The 33 entrypoints are Acpi, Pci, Routing, SharedIntx, DmaHost, StorageHost, AhciHost, NvmeHost, NvmeDiagnosticHost, VirtioHost, SerialBootHost, ConsoleHost, FramebufferLayout, UsbTopology, Fat32Host, SnapshotFsHost, SxfsVfsHost, SxfsV2Host, SxfsV3Host, SxfsV3VfsHost, PowerSyncHost, PhysicalBlockHost, PhysicalAcceptanceHost, AhciAcceptanceHost, PartitionPreflightHost, Phase8EHost, Phase8FHost, Phase8FOptimizationHost, Phase8GHost, HardeningHost, PhysicalOwnershipFence, PhysicalAcceptanceFence and Phase7E host portion. Suites named Physical are host mocks/refusal fences; no physical device is accessed. Failure-path coverage includes ATA/NVMe/VirtIO/USB contracts, ownership/quarantine, power-sync failures, malformed filesystems and allocation/rollback scenarios. This does not establish every asynchronous device timing on real hardware.

### Clean kernel builds and inspections

```sh
pwsh -NoProfile -File scripts/Build.ps1 -Regression -BootCheckpoint 0
pwsh -NoProfile -File scripts/New-Image.ps1
pwsh -NoProfile -File scripts/Build.ps1 -Phase8C -BootCheckpoint 0
pwsh -NoProfile -File scripts/New-Image.ps1 -Phase8C
pwsh -NoProfile -File scripts/Build.ps1 -BootCheckpoint 0
pwsh -NoProfile -File scripts/New-Image.ps1
pwsh -NoProfile -File tests/Inspect-Elf.ps1
pwsh -NoProfile -File tests/Inspect-Initramfs.ps1
pwsh -NoProfile -File tests/Smoke.ps1 -Production -MemoryMiB 128
pwsh -NoProfile -File scripts/Build-App.ps1 -Source userland/apps/hardening/main.c -Output build/hardening.elf
pwsh -NoProfile -File scripts/New-Image.ps1 -Hardening
```

**PASS:** builds delete stale kernel/app artifacts, recreate their temporary object directory and recompile every kernel source, so no cached kernel objects were reused. Ordinary, expanded regression and SXFS kernels compiled/linked with strict warnings. Inspections found static kernel/user ELFs without W+X LOAD segments and the expected 13 default initramfs records. Production Smoke reached the idle shell with interrupts enabled. Default image artifacts were restored after optional test-image boots; the test application is absent from the final default initramfs.

Snapshot ISO paths used below are `/workspace/work/seyrix-final-review/regression/seyrix.iso`, `/workspace/work/seyrix-final-review/ordinary/seyrix.iso`, `/workspace/work/seyrix-final-review/final-hardening/seyrix.iso` and `/workspace/work/seyrix-final-review/sxfs/seyrix.iso`, copied directly after the corresponding successful build/image steps.

### Fresh expanded CPU and syscall/privilege boots

```sh
for ram in 64 128 256; do
  python3 tests/hardening_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/regression/seyrix.iso --regression --ram "$ram" --output "build/verification/kernel-hardening-final/expanded-regression-$ram"
done
python3 tests/hardening_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/regression/seyrix.iso --regression --ram 128 --uefi-code "$SEYRIX_UEFI_CODE" --uefi-vars "$SEYRIX_UEFI_VARS" --output build/verification/kernel-hardening-final/expanded-regression-uefi
for ram in 64 128 256; do
  python3 tests/hardening_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/final-hardening/seyrix.iso --ram "$ram" --output "build/verification/kernel-hardening-final/flags-ordinary-$ram"
done
python3 tests/hardening_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/final-hardening/seyrix.iso --ram 128 --uefi-code "$SEYRIX_UEFI_CODE" --uefi-vars "$SEYRIX_UEFI_VARS" --output build/verification/kernel-hardening-final/flags-ordinary-uefi
```

**PASS:** expanded regression BIOS at 64/128/256 MiB and UEFI at 128 MiB, including all eleven state probes, stack rollback and existing scheduler/process/IPC/cancelled-worker recovery. Final native CF/DF/AC/IF, SYSRET/IRET, unprivileged administrative denial, hello and filetest passed in the same BIOS memory matrix and UEFI at 128 MiB. Some independent invocations ran concurrently; every output directory was separate. These commands describe the executed invocations without requiring concurrency to reproduce them.

### Power, storage and SXFS

```sh
python3 tests/phase7e_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/ordinary/seyrix.iso --code "$SEYRIX_UEFI_CODE" --vars "$SEYRIX_UEFI_VARS"
python3 tests/phase7e_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/ordinary/seyrix.iso --code "$SEYRIX_UEFI_CODE" --vars "$SEYRIX_UEFI_VARS" --storage-status
python3 tests/phase8c_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/ordinary/seyrix.iso --production --out build/verification/kernel-hardening-final/ordinary-storage-protection
python3 tests/phase8c_qemu.py --qemu "$SEYRIX_QEMU" --iso /workspace/work/seyrix-final-review/sxfs/seyrix.iso --out build/verification/kernel-hardening-final/sxfs-persistence
```

**PASS:** BIOS/UEFI status, reset/shutdown QMP events, explicit unsafe firmware-setup refusal and clean AHCI/NVMe/USB/VirtIO inventory. QMP events verify a guest reset/shutdown, not physical ACPI behavior. Ordinary-image write/format/mount refusals preserved hashes of every disposable image. SXFS writer/reader used distinct QEMU processes, verified 64 MiB exact file data, 4096 objects, depth 16 and matching checksums; reader disk hash matched writer's. Nine refusal scenarios plus interrupted-latest and corrupt-latest-metadata recovery passed. Protected SATA/NVMe/USB/alternate VirtIO images stayed unchanged. Live mounted SXFS refused power transition until clean unmount.

Results: `build/verification/kernel-hardening-final/ordinary-storage-protection/results.json` and `build/verification/kernel-hardening-final/sxfs-persistence/results.json`. Power runner removes its temporary virtual media by design; its PASS output is retained in `/workspace/work/seyrix-final-review/bios-uefi-power.log` and `uefi-storage-power.log`.

### Static checks and sanitizer

For each changed kernel C file, the following exact argument pattern ran with its source path and a separate output plist:

```sh
clang --analyze --target=x86_64-unknown-none-elf -std=c17 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -mno-red-zone -mcmodel=kernel -mgeneral-regs-only -I kernel/include -I kernel/include/third_party -DSEYRIX_TEST_MODE=0 -DSEYRIX_USB_POLL=0 -Xanalyzer -analyzer-output=plist SOURCE -o OUTPUT
```

**PASS, no diagnostics:** paging, syscall architecture C, core/main, graphics, xHCI, ACPI, initramfs, PMM, ELF, process, scheduler, process syscalls and syscall dispatch. Exact per-file argv/results are in `/workspace/work/seyrix-final-review/analyzer/results.json`. Default compile mode was analyzed; isolated grant behavior was independently source-reviewed and tested in a fixture build. Assembly was manually reviewed and executed through QEMU, not analyzed by Clang's C analyzer. `scan-build` and `cppcheck` were unavailable.

`tests/HardeningHost.ps1` ran production ACPI malformed-input cases with GCC `-fsanitize=undefined -fno-sanitize-recover=all`; **PASS**. `git diff --check` passed. PowerShell/Python execution compiled and exercised the changed harnesses; no formal model checker or exhaustive concurrency explorer was run.

## Failures, corrections and remaining defects

All final executed checks passed. The added spawn fixture initially failed to compile because its `ipc_owned` mock incorrectly declared a const process pointer; its declaration was corrected to the production header signature and both production/fixture variants passed. No production assertion was changed.

The reserved-length report mismatch was an actual evidence gap, not a new parser defect. New malformed/valid cases now prove the implemented guard. Source review found no concrete architectural regression from the hardening changes. No unresolved critical/high blocker remains in scope. Analyzer silence and finite host/QEMU coverage do not prove absence of all bugs.

## Security/reliability assessment and limitations

- **General-register-only ABI:** the restriction is explicit and verified. Full x87/MMX/SSE/AVX support remains deferred. Before enabling it, design per-thread aligned state buffers, CPUID/XCR0 feature/size policy, clean initial state, eager save/restore, failure/exit cleanup and cross-process leakage/preemption tests. Do not merely turn OSFXSR/OSXSAVE back on.
- **UP only:** local IRQ guards are not SMP locks. SMP enablement needs a lock-order, per-CPU entry/GS/stack state and address-space lifetime design. PMM scan latency with interrupts masked was not exhaustively bounded; responsiveness under very large memory inventories remains a follow-up.
- **Firmware compatibility:** `_S5_` parsing is a bounded static byte search, not a namespace-aware AML evaluator. Unsupported expressions fail closed; broader firmware namespace matching/semantics remain a compatibility risk. UEFI runtime-variable services remain deliberately unavailable.
- **Capabilities:** the boot shell remains trusted administrative code; children do not inherit administrative grants. GRAPHICS inheritance is intentional. No user capability-delegation API or global terminal routing redesign was introduced.
- **Power/storage:** synchronization/quiescence failures conservatively refuse or halt. Virtual-device tests do not prove all physical DMA, cache, timeout or cancellation timings. Actual full filesystem durability guarantees beyond existing SXFS commit rules are not added by this patch.
- **Platform/test coverage:** execution was Linux/POSIX plus QEMU. Windows host behavior was reviewed but not run; new native fixture executables remain POSIX-specific. The existing broad host suites and virtual-device failure models were run; every historical optional framebuffer/latency/USB-boot matrix was not rerun. Their omission is a scope limit, not a passing result.

## Physical hardware verification still required

Before advertising desktop or hardware support, use a designated test machine to verify non-destructive BIOS/UEFI boot, exception containment, IRQ behavior, keyboard/display operation, DMA32 address selection, controller timeouts/quiescence and firmware power behavior. Keep real storage read-only and do not format, repartition or overwrite it. Real CPU/firmware/controller compatibility, DMA/cache coherency and power transition success remain unverified by this report.

## Merge decision and GitHub handoff

**NOT READY TO MERGE** until physical verification and required human review are complete, within the current explicitly restricted architecture. F01–F12 and S01 have source-backed repair reasoning and appropriate host/native/QEMU evidence; all executed final checks pass and no confirmed critical/high defect remains. The follow-up changes strengthen regression prevention without enabling unsupported state handling or changing security gates. This recommendation is not a hardware certification or a repository-wide security guarantee.

The current follow-up is to be pushed without force and a draft PR opened against `main`, with the Windows test gap, physical acceptance and human review recorded as gates. No automatic merge or change to `main` is performed by this verification session. The commit SHA and actual PR URL are provided with the handoff; documentation does not predict GitHub publication success.
