# Phase 8D engineering report

Date: 2026-10-11. **Status: COMPLETE for the bounded single-vCPU QEMU scope.**

The mandatory [architecture audit](phase8d-memory-process-audit.md) preceded code
changes. Existing private address spaces, scheduler, guarded stacks, Ring3 entry,
fault containment, worker ownership and descriptor teardown were extended.
The [design](phase8d-design.md) records the layout, ownership and lifetime model.

Implemented whole-region anonymous eager mappings, exact unmap and RO/RW NX
permission changes, bounded 32-region and 1024-frame budgets, overlap/stack/range
rejection, zero fill and allocation rollback. User unmap now prunes empty private
tables. Usercopy prevalidates full spans under single-CPU IRQ exclusion. Existing
ELF loading rejects the reserved stack arena; its header workspace stays bounded
at 128. Reaping explicitly waits for worker references. User PF diagnostics decode
error bits while preserving containment and kernel fatal behavior. No syscalls
were added, and no storage authorization or production mode was broadened.

New deterministic kernel checks cover region/frame/process slot exhaustion,
4 MiB region allocation, 100 map/unmap reuse cycles, zero fill, same-VA isolation,
active protect/unmap, I/O pin rejection, actual PMM exhaustion leaving 0–7 frames,
partial data/table allocation rollback, readonly/NX user faults and three-page
usercopy including invalid-tail atomicity and zero-length compatibility.
Regression-only diagnostic checkpoints force termination from real workers
while native syscall callers are blocked, verify the lifetime pin and busy-state
unwind, and ensure user code never resumes after cancellation. The fixture skips
the unrelated benchmark/read workload; production contains no fixture caller.
Two further cases run the production `vfs_io` bridge with arguments on the
blocked syscall stack. After requesting termination the worker yields, accesses
and updates that stack argument, and the caller verifies completion before
pending termination applies. Repetition verifies bridge reuse and exact recovery.

| Change | Source |
| --- | --- |
| Region preflight, eager allocation, whole-region protect/unmap, rollback | `kernel/process/regions.c`, `kernel/include/seyrix/process.h` |
| Empty private table reclamation, privileged leaf permission updates | `kernel/arch/x86_64/paging.c`, `kernel/include/seyrix/vmm.h` |
| Full-span copy validation and IRQ exclusion | `kernel/memory/usercopy.c` |
| Reserved stack arena and bounded existing ELF header workspace | `kernel/process/elf.c` |
| Lifetime/reap checks, PF decoding and anonymous hardware fault probes | `kernel/process/process.c` |
| Diagnostic worker ownership and cancellation fixtures | `kernel/syscall/syscall.c`, `kernel/core/main.c`, `kernel/include/seyrix/syscall.h` |
| Deterministic memory/copy tests and build wiring | `kernel/memory/process_memory_test.c`, `scripts/Build.ps1` |
| Runner and command/exit evidence | `tests/Phase8D.ps1`, `tests/Smoke.ps1` |

Earlier dirty storage, filesystem, shell, firmware and Phase8A–8C work was
preserved. No commit, reset, physical authorization change or raw disk I/O was
performed by this phase.

## Commands and evidence

```powershell
./tests/Phase8D.ps1 -SkipRegression # exploratory matrix before final additions
./tests/Phase8D.ps1                # final implementation and regression suite
./tests/Fat32Host.ps1             # supplemental VFS/FAT32 host checks
./tests/Phase8D.ps1 -SkipRegression -EvidenceName phase8d-final
./tests/Phase8CQemu.ps1 -Production # restored final ordinary ISO protection
git diff --check
```

Evidence is under `build/verification/phase8d/`: the regression ELF/ISO,
RAM serial/register/QEMU/stdout logs, QEMU command/PID/exit JSON, PMM matrix and
runner summary. `build/phase8d-full-run.log` captures all child stdout/stderr.
The runner records a compact reference to prior Phase8C outputs in
`prior-phase8c-manifest.json` by default. Use `-SnapshotPriorEvidence` only when a
full copy is specifically required; this avoids duplicating the multi-GiB QEMU
fixtures on each independent evidence run.
Both Phase8D runner invocations, the supplemental host runner and the final
ordinary-ISO protection runner exited 0.
The final runner restores an ordinary production ISO in its finally block.
The exploratory matrix is not final acceptance evidence.

The full regression invocation passed Phase0–5C, physical writer refusal and
physical-block host contracts, SXFS v3 host/VFS/native persistence/recovery,
three live interruption pairs and ordinary write rejection, plus BIOS/UEFI
power and synchronization tests. Phase8C's `-SkipRegression` avoided recursively
repeating Phase8A/8B; those older complete suites were not separately rerun here.
FAT32 host checks were executed separately and are now also wired into future
full Phase8D runs. No full Phase6/7 peripheral suite or physical validation was
executed or claimed.

The final matrix was rerun after the diagnostic/VFS cancellation fixtures and
the copy-in sentinel assertion were complete. Its retained ELF/ISO and source
hashes represent the final kernel tree. All profiles verify both new blocked
worker fixtures and every new Phase8D marker. The full suite and final matrix
are complementary evidence; the final invocation's skip flag does not count as
having run the full regressions again.

| RAM MiB | Final memory PMM baseline | Final memory PMM after | Interactive baseline/after |
| ---: | ---: | ---: | ---: |
| 64 | 14994 | 14994 | 14977 / 14977 |
| 128 | 31345 | 31345 | 31328 / 31328 |
| 256 | 64047 | 64047 | 64030 / 64030 |

Each interactive RAM run created, terminated and reaped 68 processes, completed
66 waits, contained one child fault and ended with zero process slots and zero
open handles. The no-serial framebuffer session also passed. Each final memory
boot verifies 100 region reuse cycles, 100 actual process cycles, 1024-page
mapping capacity, all 0–7-frame rollback cases, exact RO/NX PF errors, full-span
usercopy and four real blocked-worker cancellation cases. The allocation
failure tests use the real allocator, not an injected success/failure stub.

Static RAM cost is 210240 bytes for the fixed process table, an increase of
181344 bytes over the audited layout. Maximum user payload per process is 4 MiB;
private page tables and guarded kernel stacks are additional. PMM counts above
measure available managed frames, not total kernel RAM consumption.

Final evidence is `build/verification/phase8d-final/`: `results.json`,
`runner-summary.json`, per-RAM serial/register/stdout/stderr and command/PID/exit
JSON, `source-sha256.json`, `artifact-sha256.json`, regression ELF/ISO and transcript.
`build/phase8d-final-run.log` retains all child output. The complete regression
output is `build/phase8d-full-run.log`; Phase1/2/5A/5B logs remain under
`build/verification`, current Phase8C cases under `build/verification/phase8c`,
and interactive copies/counts plus FAT32/PowerShell parse results under
`build/verification/phase8d`. Windows PowerShell 5.1 parsed changed build/test
scripts without errors. `git diff --check` passed.

Final regression kernel SHA256:
`0102f69a8a217d63a4d40871b01b9966e83abd91466eba7dabe654888ef0a00e`.
Final regression ISO SHA256:
`815bccbeb690f182097262d89b67c7376f129a61ab0cd836260a5ca7fde144f0`.
Restored ordinary ISO SHA256:
`91a48d2a8eae9c4748e242ab19f7ad17a281e4385718678bc0e297a36a24a974`.
Its map excludes SXFS entry points and the regression-only cancellation fixtures.

QEMU is q35/TCG/single-vCPU at 64, 128 and 256 MiB. Smoke verifies serial markers,
idle CPU registers, CR0.WP, EFER.NXE, active CR3 and exact existing lifecycle counts;
then the host stops QEMU. Its recorded host-stop exit is not a guest exit syscall.
All three final smoke hosts recorded QEMU exit `-1` after successful marker and
register verification; the PowerShell runner exit was 0. Live storage cuts also
terminate host QEMU processes deliberately, independently of user-process
cancellation tests. Reset/shutdown checks use observed QMP events.

## Limits

Eager anonymous allocation only, exact whole-region operations, fixed process/
region/frame budgets, one-page user stacks, no stack growth, no SMP/side-channel
claim, no FP/SIMD/TLS support. Privileged kernel physical mapping and supervisor
HHDM writes remain available to trusted kernel code. Demand paging is deferred
with rationale and tested eager bounds in the design. No physical hardware test
or physical SXFS mount/write is claimed. Work stops before Phase8E/GUI/Wine/
networking.
