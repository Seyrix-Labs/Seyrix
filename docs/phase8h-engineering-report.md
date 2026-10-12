# Phase 8H engineering report — independent preparation

Overall phase status: **PENDING**. Deep Security Scan: **BLOCKED before start**.
This report records the continuation explicitly permitted after that blocker;
it does not report a replacement audit or security-scan findings.

## Completed preparation

- Recorded the clean initial `main`/HEAD state and created a verified external
  Git bundle, source archive, tracked hashes and ignored-file inventory.
- Resolved tool executables, recorded versions and SHA256 hashes, and verified
  the pinned Limine checkout. See [baseline](phase8h-baseline.md).
- Checked official permission-profile documentation and the relevant local
  configuration keys. Documented the supported read-only setting and its
  conflict with the active full-access legacy setting. No configuration changed.
- Mapped [subsystem invariants and lifetime boundaries](phase8h-invariants.md)
  from existing design documents and interfaces, with explicit historical limits.
- Inspected [existing test coverage and missing acceptance evidence](phase8h-test-coverage.md).
- Added `tests/Phase8H.ps1` as an independent baseline runner. Each invocation
  preserves existing outputs by creating a new source copy and evidence directory.
  It cannot mark Phase 8H complete or invoke a security scan.

Existing baseline test results and exact evidence paths are recorded in the
[stress report](phase8h-stress-report.md). They establish only the tested
workloads and configurations.

The selected baseline completed successfully: nine initial host runners and
the full configured Phase 8G chain exited 0. IPC, native ELF, graphics and
memory/process cases passed at 64/128/256 MiB with exact per-workload PMM
recovery. The final ordinary image passed existing packaging checks. Historical
preservation passed for 16,079 file metadata records and 8,883 content hashes.

The supplemental `-StorageBaseline` invocation also exited 0: sixteen outer
steps cover NVMe 512/4096-byte reads, multi-disk AHCI reads, thirteen SXFS
persistence/identity/corruption cases, three live commit interruptions and
ordinary-image write refusal. Its guests use 128 MiB for read tests and 256 MiB
for SXFS. Historical preservation passed for 17,155 metadata records and 9,339
content hashes, including prior Phase 8H evidence. Storage DMA/IRQ/process/file
handles return to zero; read-guest free-frame deltas equal the separately
reported retained architecture tables. The stress report preserves the exact
counters and limits. This completes the selected independent preparation;
it does not unblock the security scan or complete Phase 8H.

## Changes and verification boundary

No production kernel, assembly, driver, userland, storage authorization or
historical test file was edited. The roadmap now distinguishes Phase 8H
preparation from acceptance. New documents record pending work without filling
the blocked finding register with inferred results.

One defect in the newly written preparation runner was found before any baseline
test: PowerShell splatted a scalar version argument as individual characters.
The runner now uses a typed string array. The failed attempt is preserved and
the successful version probes are recorded independently. This is a preparation
tool correction, not a finding against Seyrix or the blocked scan.

The baseline uses the existing kernel sources and host mock seams. Guest runs
use a private ISO, virtual input, and, for the supplemental storage selection,
disposable regular-file disk images. They use one vCPU, BIOS q35/TCG and selected
64/128/256 MiB profiles. Physical
writer refusal tests stop before compilation/I/O; host storage tests use memory
or regular-file fixtures. No physical storage device is attached or written.

## Remaining work and safe continuation

The user must apply and activate the supported managed read-only profile as
described in [the configuration handoff](phase8h-security-audit.md). The runtime
must actually supply that profile before any scan continuation. Do not retry
under full access, downgrade permissions, or create a replacement scan.

Stage B production-code review, confirmed-finding validation/fixes, Stage C
additional mixed stress, Stage D measurement/optimization, Stage E full Phase 8H
acceptance and Stage F final acceptance remain pending. Existing baseline runs
are preparation for those stages, not evidence that they occurred.

Keep every preparation attempt and the external checkpoint. Use a fresh evidence
directory for any future run; do not overwrite the archived source snapshot or
historical acceptance folders. Do not run physical write tests or start Phase 9A.
