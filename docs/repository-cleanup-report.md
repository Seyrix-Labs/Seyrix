# Repository cleanup report

Date: 2026-10-10 (Europe/Budapest)

## Scope and safety boundary

This cleanup was performed after Phase 7D physical SATA acceptance. No physical disk command, raw-device write, destructive hardware test, or acceptance re-run was executed. Kernel runtime behavior and disk identity/write authorization checks were not changed. The pre-existing Phase 7D implementation changes in the working tree were preserved.

The canonical evidence bundle is `build/physical-phase7d-acceptance-20261010-120609`. It remains byte-for-byte present with its image, SHA-256 file, manifest, compiled profile, source hashes/snapshot, logical readback, GPT audit, physical procedure, validation results, and validation logs. The image SHA-256 before and after cleanup is `34E522796C402938D61CD81AB985BAD5EDFF15C93B81B4B1F7289A6D34459566`.

## Storage usage

The audit excluded `.git` from the repository working-tree total.

| Measurement | Bytes | MiB | GiB |
|---|---:|---:|---:|
| Before cleanup | 35,919,117,237 | 34,255.14 | 33.45 |
| After cleanup and final verified build | 894,681,992 | 853.24 | 0.83 |
| Reclaimed | 35,024,435,245 | 33,401.90 | 32.62 |

Before cleanup, `build/` occupied 35,909,271,319 bytes (34,245.75 MiB), over 99.9% of the working tree. Its largest category was `build/verification/` at 16,062.57 MiB. Dozens of superseded Phase 7D candidate directories occupied roughly 0.3-0.8 GiB each. The largest individual files were generated raw images: one 512.33 MiB image, several 256.85 MiB images, and many duplicated 128 MiB USB/acceptance images.

After cleanup, `build/` is 844.31 MiB:

- 705.07 MiB canonical Phase 7D package (preserved evidence and reproducibility snapshot).
- 128 MiB final `seyrix-usb.img`.
- 4.86 MiB final hybrid BIOS/UEFI ISO plus 4.46 MiB ISO staging content.
- About 1.9 MiB of kernel, maps, initramfs, user programs, UEFI variables, and final smoke logs.

Source, documentation, scripts, and tests together remain small (under 2 MiB excluding the pinned Limine tool checkout). The tool checkout is 7.13 MiB and was retained because it is a pinned build dependency, not a cache.

## Removed generated content

No tracked file was deleted. Cleanup removed only approved generated-output locations:

- `build/verification/`, including stale QEMU disks, copied source trees, screenshots, serial/QEMU logs, and abandoned test outputs.
- All earlier `physical-phase7d-*` candidates, diagnostics, boot-checkpoint packages, raw-serial packages, partition-preflight packages, Patriot candidates, and the three superseded acceptance packages from 11:51, 11:56, and 11:59.
- Superseded physical console and storage identity packages.
- Duplicate root and nested ISO/IMG/QCOW2 files, compiled objects, DLL/LIB host fixtures, copied binaries, PPM screenshots, temporary edit scripts, logs, and staging directories.
- Root-level diagnostic/debug logs from framebuffer, console, AHCI, NVMe, read-test, Phase 7C, and Phase 7D investigations.
- Python `__pycache__` and stray `.idea` directories under source paths.

The full deletion set was 496 generated top-level items/trees selected by the cleanup script. Large nested files were removed through their approved parent trees rather than by broad extension searches outside those trees.

## Artifact management changes

- Historical behavior at the time of this report: `Clean-Build.ps1` accepted `-DryRun` and `-IncludeAcceptanceEvidence`. The 2026-10-13 follow-up below supersedes those cleanup semantics; the current script is a safe compatibility wrapper around `Clean.ps1`.
- Build compiler intermediates now use `build/.tmp/build`; a successful build removes that directory automatically. Failed builds retain temporary objects for diagnosis.
- Added `tests/Regression.ps1 -Mode Normal|Full`. Normal performs build/static inspection plus BIOS CD and UEFI USB boot. Full invokes the complete Phase 0-7D chain.
- Added an explicit `Smoke.ps1 -Production` path. Production images are validated by reaching the interactive shell and an interrupt-enabled halted state; existing regression/fault-image expectations remain unchanged.
- Replaced the broad `docs/*` and `scripts/*` ignore rules with generated-artifact, cache, image, log, and IDE rules. Source, scripts, tests, and documentation are no longer accidentally hidden from `git status`.

## Test suite audit

Classification is based on source inspection, wrapper call relationships, and the successful focused/normal runs below. Helper fixtures (`.c`/`.py`) inherit the status of their invoking suite unless stated otherwise.

### ACTIVE — retained

| Area | Suites |
|---|---|
| Primary gateways and milestones | `Regression`, `Phase1`, `Phase2`, `Phase3`, `Phase4`, `Phase5A`, `Phase5B`, `Phase5C`, `Phase6A`, `Phase6B`, `Phase6B1`, `Phase6B2`, `Phase6B3`, `Phase6B4`, `Phase7A`, `Phase7B`, `Phase7C1`, `Phase7C2`, `Phase7C3`, `Phase7D` |
| Build/image inspection and boot | `Inspect-Elf`, `Inspect-Initramfs`, `Inspect-UsbImage`, `Smoke`, `Interactive`, `UsbBoot` |
| Memory, PCI, interrupts, scheduling support | `Acpi`, `DmaHost`, `Pci`, `Routing`, `RoutingNegative`, `SharedIntx` |
| Display, console, keyboard | `ConsoleBaseline`, `ConsoleHost`, `ConsoleQemu`, `ConsoleReadOnlyRegression`, `ConsoleVisibility`, `DescriptorFramebuffer`, `EarlyFramebuffer`, `Framebuffer`, `FramebufferLayout`, `FrozenFramebuffer`, `NoSerialFramebuffer`, `StartupFramebuffer`, `UsbKeyboard`, `UsbNegative`, `UsbTopology`, `UsbTopologyRejected` |
| Filesystem and generic storage | `Fat32Host`, `Fat32Qemu`, `StorageHost`, `StorageQemu`, `VfsRegression`, `WritableStorageQemu` |
| NVMe | `NvmeDiagnosticHost`, `NvmeHost` |
| AHCI/SATA | `AhciAcceptanceHost`, `AhciHost`, `AhciQemu`, `AhciStorageQemu` |
| USB storage | `UsbStorageQemu` |
| VirtIO block | `VirtioHost`, `VirtioStorageQemu` |
| Physical acceptance safety/read-only evidence | `PartitionPreflightHost`, `PhysicalAcceptanceFence`, `PhysicalAcceptanceHost`, `PhysicalAcceptanceQemu`, `PhysicalAuthorizationDiagnosticQemu`, `PhysicalBlockHost`, `PhysicalOwnershipFence`, `PhysicalStorageIdentityQemu` |

`Phase3` and `Phase4` are thin cumulative wrappers, but are retained as stable milestone entry points and because their runtime markers are validated downstream. Their disk cost is negligible and removing them would break documented workflows. The focused QEMU scripts are not redundant: they cover distinct controllers, firmware, block sizes, IRQ modes, fault injection, or safety conditions.

### BROKEN — retained for investigation/history

| Suite | Finding and disposition |
|---|---|
| `PhysicalStorageWriteQemu` | Cannot currently complete because `Build.ps1 -PhysicalStorageWriteTest` is intentionally fenced. This is a deliberate production safety failure, not evidence that authorization should be weakened. Retained because it documents the legacy path and failure cases; it must not be re-enabled without a reviewed ownership manifest, replay/expiry validation, and run-bound confirmation design. |

### REDUNDANT / OBSOLETE / UNKNOWN

No suite was proven wholly redundant or obsolete, and no suite remains UNKNOWN after source/wrapper inspection. Therefore no test source was deleted. Generated outputs from old test runs were removed because they are reproducible and are not regression coverage themselves.

## Infrastructure consolidation

The new `Regression.ps1` gateway removes repeated operator setup for normal versus full runs, and the dedicated build temp directory centralizes compiler intermediate ownership/cleanup. Existing `scripts/Common.ps1` remains the single source for root/build discovery, tool lookup, pinned Limine checks, QEMU discovery, and UEFI firmware discovery. Existing focused QEMU runners were retained because their topology and fault matrices differ materially; a wide rewrite would add regression risk without meaningful disk savings.

One maintainability opportunity remains: introduce a shared QEMU process/QMP lifecycle helper in a separate, behavior-preserving change, then migrate runners incrementally with before/after transcript comparison. It was not combined with this cleanup because the focused Phase 7D runners currently pass and their exact argument ordering/topologies are acceptance-sensitive.

## Verification results

| Check | Result |
|---|---|
| Cleanup dry run | PASS; 497 report lines, no deletion, canonical package present |
| Clean normal build | PASS; C17 warnings-as-errors kernel and user programs built |
| Successful-build temp cleanup | PASS; `build/.tmp/build` absent after build |
| ELF inspection | PASS; static x86-64, four non-W+X LOAD segments; independent user ELF two non-W+X segments |
| Initramfs inspection | PASS; 13 records, exact bytes/permissions, 101,777 bytes |
| BIOS boot | PASS; production shell reached, CPU halted idle, IF enabled |
| UEFI raw USB boot | PASS; production shell reached, CPU halted idle, IF enabled |
| USB image structure | PASS; protective MBR, primary/backup GPT and CRCs, FAT32 metadata/mirrors, exact boot files |
| Phase 7D host regressions | PASS; block/GPT, scratch signatures, NVMe, AHCI, USB/xHCI/BOT, VirtIO, failure/no-retry/ownership cases |
| Phase 7D QEMU matrix | PASS; BIOS/UEFI, default/INTx, 512/4096, four backends, 32 restoration hash pairs |
| Acceptance bundle integrity | PASS; SHA-256 unchanged (`34E522...59566`) |
| Unexpected tracked deletions | PASS; none reported by `git status` |

The complete historical Phase 0-7D chain was not rerun after cleanup; the focused Phase 7D run used `-SkipPriorRegressions`. The canonical bundle already records the prior surrounding regression acceptance, while this cleanup reran the areas most exposed to build/test infrastructure changes plus both firmware boot paths. `tests/Regression.ps1 -Mode Full` is available for an exhaustive rerun.

## Remaining opportunities and risks

- The canonical package is 705 MiB because it contains a reproducibility source snapshot and validation artifacts. It should remain intact until evidence retention policy explicitly permits archival outside the repository.
- Normal verified outputs account for another ~139 MiB, primarily the 128 MiB USB image. They are reproducible and can be removed with `Clean-Build.ps1` when not needed.
- The full regression chain can recreate many GiB. Individual suites place evidence under `build/verification/`, which current cleanup deliberately preserves.
- The old `-IncludeAcceptanceEvidence` option no longer exists; current cleanup has no mode that deletes acceptance evidence.
- The working tree contains pre-existing uncommitted Phase 7D source, tests, scripts, and documentation. Cleanup did not attempt to commit, revert, or reinterpret those changes.
- The legacy physical-write QEMU suite remains intentionally non-runnable. This unresolved state must never be “fixed” by weakening the production fence.

## 2026-10-13 build-directory follow-up

The Windows checkout measured 107,495,760,291 bytes (100.11 GiB) before cleanup.
`build/verification` accounted for 98.27 GiB, dominated by raw disk fixtures,
framebuffer captures, and recursively copied prior-acceptance evidence. Those
artifacts were retained because the test scripts explicitly preserve them.
Allowlisted compiler/build outputs and `build/iso-root` were removed. After the
clean kernel build, ISO/USB regeneration, BIOS/UEFI boot verification, and keeping
the new verification capture/logs, the final tree measured 107,490,377,949 bytes
(100.108 GiB), a net reduction of 5,382,342 bytes (5.13 MiB). Current category
totals are 92.17 GiB of `.img`, 6.61 GiB of `.ppm`, 0.68 GiB of `.iso`, 0.25 GiB
of `.fd`, 0.04 GiB each of logs and `.qcow2`, and 11.6 MiB of object/host outputs.

Current `Clean.ps1` is dry-run by default. `-Apply` requires typing a confirmation;
`-Full` includes reproducible direct build outputs. Both modes preserve the
verification tree, physical acceptance bundles, user images, logs, screenshots,
and `seyrix.iso` / `seyrix-usb.img`. Phase 8E/8F now inventory prior evidence by
default; `-SnapshotPriorEvidence` requests a full duplicate snapshot for a run.

## Verification history storage follow-up — 2026-10-13

The second audit measured `build/verification` at 98.27 GiB and `build/` at
100.108 GiB. It identified 2,508 reproducible payload files in historical
snapshot roots, totaling an estimated 80.67 GiB. The user approved deleting that
exact set, while preserving compact reports/logs, source/configuration, Git
metadata, current root ISO/USB images, and paths marked physical or hardware.
The execution policy rejected the deletion command before it ran. No files were
deleted, so recovered space is 0 GiB and the build remains 100.108 GiB; the
target below 20 GiB has not been reached.

`Clean.ps1 -Full` now includes the same fixed historical snapshot roots and
generated-file allowlist while remaining a dry run unless `-Apply` is supplied
and the typed confirmation is accepted. Phase 8C–8F now record prior evidence
inventories by default, and Phase 8G discards its temporary fixture images after
host regression restoration. PowerShell parsing, `git diff --check`, and the
`Clean.ps1 -Full` dry run passed. A normal kernel build and ISO/USB regeneration
passed. BIOS production smoke, regression USB UEFI/framebuffer smoke, and
production USB UEFI smoke passed; the production ISO/USB were restored and left
at the project build root. No storage cleanup was completed, and the project
still requires a local run of `Clean.ps1 -Full -Apply` to reclaim the reviewed
historical artifacts.
