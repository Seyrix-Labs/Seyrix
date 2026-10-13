# Phase 8E engineering report

Date: 2026-10-11. **Status: COMPLETE for bounded single-vCPU QEMU acceptance.**

The [source audit](phase8e-executable-audit.md) preceded implementation and found
the required ELF/VFS/Ring3 foundations already present. Phase 8E extends that
path rather than replacing it. Existing uncommitted Phase 8A–8D/storage work
and previous acceptance documents are preserved.

Implemented stricter bounded ELF preflight (ABI/header flags, all program-header
extents, page overlap, existing leaves and file-backed entry), a native argc/argv
startup vector, validated spawn argument copying, atomic parent/thread ownership,
app-only Windows Clang/LLD builds and post-link validation. The shell passes its
arguments and reports launch error codes. Initramfs `/test/` has an explicit
no-execute policy through an optional filesystem callback; other filesystem
policies and all physical-write/format gates retain their existing behavior.
The independent nativehello app verifies writable data/BSS, argument passing,
runtime file read/close, normal exit, status 23 and deliberate UD2 containment.

| Responsibility | Sources |
| --- | --- |
| ELF validation, zero-fill and rollback | `kernel/process/elf.c` |
| Child stack vector and publication | `kernel/process/startup.c`, scheduler, process/syscall headers |
| Parent pointer copying and launch policy | `kernel/syscall/process_syscalls.c` |
| Native runtime and shell | CRT, libc wrappers/header, shell main |
| Independent builds and packaging | `Build-App.ps1`, `Validate-App.ps1`, image/initramfs fixture switch |
| Production parser/startup host checks | `elf_host.c`, `phase8e_host.py`, `Phase8EHost.ps1` |
| QEMU and regression orchestration | `Phase8EQemu.ps1`, `Phase8E.ps1` |

## Measured native acceptance

The final invocation passes **44 host cases**, using production ELF and
startup code with bounded host PMM/VMM/VFS seams. Both memory-image and file-read
paths are exercised. Cases cover invalid magic/class/endian/ABI/machine/type,
header counts/sizes, truncation, offset/address overflow, dynamic/interpreter/TLS,
W+X/no-read/unknown permissions, invalid entry, stack/segment/page overlap,
alignment, real linked file-byte/BSS contents, mock allocation failure and
VFS error reads with exact mock frame recovery. Startup checks cover oversized
count/bytes, invalid offsets, missing terminators and maximum legal vector,
aligned stack and child-pointer representation. These are host seam tests,
not hardware PMM/isolation proof.

Real QEMU q35/TCG/single-vCPU keyboard-driven shell acceptance passes:

| RAM MiB | PMM before | PMM after | Created/terminated/reaped | Waits | Faults |
| ---: | ---: | ---: | --- | ---: | ---: |
| 64 | 14968 | 14968 | 466 / 466 / 466 | 24 | 1 |
| 128 | 31319 | 31319 | 466 / 466 / 466 | 24 | 1 |
| 256 | 64021 | 64021 | 466 / 466 / 466 | 24 | 1 |

Every profile ends with zero process slots, zero handles, zero invariant failures
and shell status 0, with three remaining kernel thread slots. It executes 24 valid native programs, including maximum
16-argument startup, status 23, one fault and 20 repeated launches. Invalid ELF creates and immediately reaps rejected children; missing and denied paths create none.
The shell itself accounts for the remaining process. Twenty-two normal examples
verify argument count/byte and invalid pointer rejection through actual syscalls,
plus VFS read/close and 20 invalid ELF launches each while their parent remains alive (440 rejection/rollback checks per profile). Denied `/test/noexec` contains the valid app's exact bytes;
`/bin/badelf` contains invalid bytes. This separates permission and format failure.

The app/kernel/ISO/archive hashes and source snapshot are recorded in
`build/verification/phase8e-final/artifact-sha256.json` and `source-sha256.json`.
Per-RAM JSON records commands, PID, host QEMU exit and counts, with serial,
register, stdout and stderr logs. QEMU host exit -1 is the harness's deliberate
stop after checks, not the user's exit syscall. App exit statuses are checked
independently through the native wait path.

## Commands and regression evidence

```powershell
./scripts/Build-App.ps1 -Source ./userland/apps/nativehello/main.c
./tests/Phase8EHost.ps1
./tests/Phase8E.ps1 *> build/phase8e-full-run.log
git diff --check
```

An exploratory 64 MiB native test found an incorrect fixture expected text
length (status 96). The example was corrected to use the literal's sizeof;
the successful full matrix uses that corrected source. An initial host startup
fixture also needed its supervisor alias initialized before calling production
startup; this harness fault was corrected before the 44-case acceptance run.
No exploratory failure is counted as acceptance. Full-run logs and the fresh
matrix supersede exploratory observations.

Subsequent source review found that the new atomic publication initially assigned
parent ownership even when no thread was created. That retained a failed child
until parent death, so the preliminary matrix's end-of-shell recovery was
insufficient proof of immediate failure cleanup. Ownership now publishes only
after successful thread creation, still with IF clear. Final native acceptance
passed under `phase8e-final`, with each of 22 normal app runs performing 20
invalid launches while its parent is alive. The preliminary 26-process matrix remains in phase8e; the table above records the final 466-process matrix.

`Phase8E.ps1` writes a compact prior-evidence inventory by default (a full copy
is opt-in with `-SnapshotPriorEvidence`), runs the native matrix, then invokes
`Phase8D.ps1 -EvidenceName phase8d-8e`.
That includes the Phase8D memory matrix and complete Phase0–5C chain, physical
writer fence, physical-block host contracts, FAT32 host, SXFS v3 core/VFS/native
persistence and live interruption, ordinary write refusal and BIOS/UEFI power
checks. The full invocation completed with exit 0 and both full-regression flags true.
The original Phase8D acceptance evidence remains separate from this new run.

Changed PowerShell scripts parse cleanly and git diff --check passed during
implementation. Final execution and ordinary-image restoration passed; aggregate evidence is recorded below.

## Limits and tradeoffs

ET_EXEC only, no relocations/PIE/dynamic linker, no TLS/FP/SIMD/managed runtime,
one guarded stack page without growth, fixed 16-argument/1,024-byte startup,
12 process slots and 1,024 owned frames per process. Sections/debug metadata are
not interpreted; segment payloads are streamed through VFS. App-only validation
reserves one frame for the initial stack. There is no concurrent writable-file
snapshot, installer, hot deployment, full POSIX environment or PATH system.
Initramfs no-execute policy is subtree based; FAT32/SXFS have no Unix ownership
or execute bits. Optional new-app SXFS launch was not performed; existing SXFS
native load/lifecycle regressions are the relevant shared-path evidence.
No physical storage authorization, raw disk I/O or hardware acceptance is added.
Work stops at Phase8E, with no Phase8F or graphical development.

See [design](phase8e-design.md), [development guide](native-application-development.md)
and [final acceptance](phase8e-final-acceptance.md).

## Final evidence reconciliation

The full configured regression invocation exited 0. After fixing failed-child
publication, `Phase8E.ps1 -SkipRegression -EvidenceName phase8e-final` and
`Phase8D.ps1 -SkipRegression -EvidenceName phase8d-8efinal` both exited 0.
Final memory baseline/final pairs are 14992/14992, 31343/31343 and 64045/64045.
`Phase8CQemu.ps1 -Production` passed against the last restored ordinary ISO;
all four protected virtual disk hashes remained unchanged. ELF inspection and
all 13 ordinary archive records passed. Source hashes match the accepted final
snapshot, and git diff --check passes. This is complementary evidence, not a
claim that the skip runs executed the full chain again.

The final app also rebuilt byte-identically with Windows PowerShell 5.1:
SHA256 `17701D41D350DD39B18E543C450EB9A680CB0BCF6F4FFC7A1267D7CE71209B0C`.
The restored ordinary ISO SHA256 is
`5F15B3716AA3E16EC84CF7E04D7A3858363CFB0984D02AB7148AA78F6F75E886`.
ISO reproducibility is not claimed. Aggregate results and retained per-profile
commands/logs are in `build/verification/phase8e-final/final-acceptance.json`.
The configured regression scope is listed above; standalone full Phase8A/8B
and unrelated Phase6/7 peripheral suites were not rerun by this chain.

