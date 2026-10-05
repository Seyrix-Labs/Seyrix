# Seyrix project rename verification

Executed 2026-10-05 with Windows PowerShell 5.1.

The working tree already contained the project rename and Phase 4 implementation
when this verification began. Existing edits and untracked Phase 3/4 files were
preserved. This task introduced no kernel changes, test changes, or Phase 5 work.

## Identity inventory

- Public headers moved to `kernel/include/seyrix/`: arch, boot, cpu, irq, log,
  panic, pmm, sync, time and vmm headers. Scheduler and process headers also use
  this directory. All project includes use the new path.
- Include guards, architecture guards and build test macros use `SEYRIX_*`,
  including `SEYRIX_TEST_MODE` and `SEYRIX_TEST_PANIC`.
- Tool overrides use `SEYRIX_CLANG`, `SEYRIX_LLD`, `SEYRIX_QEMU`,
  `SEYRIX_XORRISO` and `SEYRIX_GIT`.
- Kernel banner, panic/exception prefixes, owned CR3 diagnostics, boot menu,
  smoke expectations, build messages and documentation use Seyrix.
- Build/link, ELF inspection, ISO staging and QEMU scripts agree on
  `build/seyrix-kernel.elf` and `build/seyrix.iso`; the staged kernel is
  `build/iso-root/boot/seyrix-kernel.elf`.
- README, architecture, boot, build, memory, process, POSIX, roadmap,
  verification, Wine and phase reports consistently use the new identity.
  Technical content and version numbers were preserved during this task.

## Executed regression proof

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Phase4.ps1
```

Returned exit code **0**. This invokes Phase3, Phase2 and Phase1 scripts and
performs cleanup, dependency validation, complete rebuilds, ELF inspection,
QEMU boot tests and final normal-image restoration. No skip-clean option was used.

- BIOS CD boot, q35, TCG, one CPU, 64/128/256 MiB normal boots passed, both
  initially and after final image restoration.
- Divide, InvalidOpcode, PageFault, Guard, StackOverflow, WriteProtect,
  NoExecute, MissingResponse, MalformedResponse, Memory, Timer and Unrouted
  modes passed at 128 MiB. Phase 0 panic passed.
- Missing-compiler and mismatched-smoke negative controls rejected the expected
  failures. Tests and assertions were not weakened or disabled.
- PMM/VMM, IRQ/PIC/PIT, scheduler, register preservation, preemption, blocking,
  thread reaping and memory-recovery assertions passed.
- CPL3/gateway round-trip, process-private memory isolation in both directions,
  kernel read/write/execute rejection, code write protection, data/stack NX,
  both user stack guards, fault containment and exact PMM recovery across
  100 process lifecycle cycles passed.
- ELF checks passed: static x86-64, four non-W+X LOAD segments and executable
  higher-half entry. Normal bootable artifacts were restored at suite completion.

Evidence remains in `build/verification/phase1-suite.log`, `phase2-suite.log`
and per-mode serial/register/QEMU logs, including
`Phase2-Normal-{64,128,256}-*`. These are ignored generated files.

## Final audit and cleanup

Audits included hidden/ignored files, binary-aware occurrence searches and
repository child path names, excluding Git metadata from content modification.
No old-name references remain in project source, scripts, configuration,
documentation or repository child filenames/directories.

The clean suite removed the old build directory and regenerated all artifacts.
Remaining old-name occurrences were individually inspected: generated object
debug information, kernel ELF debug information (also copied into the ISO),
`build/kernel.map`, and the two suite transcripts record the physical checkout
directory's original name. They are accurate host paths, not system identity.
The checkout root was left in place to respect the repository-only filesystem
scope. No binary replacement or debug stripping was performed.

Git history and metadata were retained. Third-party Limine code and its pinned
checkout were unchanged. UEFI execution and physical hardware are outside the
existing BIOS regression suite and were not tested.

Repository project-identity rename: **complete**. Physical checkout root name:
retained as an intentional host-path exception.
