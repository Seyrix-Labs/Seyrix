# Phase 8H baseline

Status: independent Stage A preparation recorded. Deep Security Scan is
**BLOCKED** before starting. Phase 8H acceptance is **PENDING**. See the
[configuration handoff](phase8h-security-audit.md),
[subsystem contracts](phase8h-invariants.md), and
[test coverage inventory](phase8h-test-coverage.md).

## Initial repository state

Inspection on 2026-10-12 (Europe/Budapest) found branch `main`, HEAD
`1f0a3d7a3665ea95d5feea26c62691d848077bb1` (`feat(kernel): complete native APIs
through phase 8g`). The index and working tree were clean. There were 515 tracked
files, no non-ignored untracked files, and 15,336 ignored/generated files.
No applicable AGENTS.md was found in the repository or its ancestor directories.
No reset, restore, checkout, cleanup, commit, or branch mutation was performed.

## Recoverable checkpoint

Before source edits, a verified full Git bundle and HEAD source archive were
created outside the repository:

`C:\Users\quake\Desktop\Coding\Seyrix-phase8h-checkpoint-20261012-172821`

- `repository.bundle`: SHA256 `5C83A7B3FAB697442E11A68816AF977A470D3D47FFB720305FAA00CA4E3A9470`.
- `source-head.zip`: SHA256 `62C99720FE84CE220A7F1CFD700D09DBA37EFBFCDF45266D2FF4928FE469F358`.
- `git-status.txt`, `git-index.txt`, `untracked.txt`: initial Git inventory.
- `source-sha256.json`: SHA256 of every initial tracked file.
- `ignored-inventory.json`: every ignored file's path, byte length, and modification time.
- `bundle-verify.txt`: successful Git bundle verification.

The bundle/archive preserve committed sources, not ignored build evidence.
Existing ignored evidence remains in place. Restore sources into a **new**
directory from the bundle or archive; do not reset this working directory.

## Artifact boundaries

`.gitignore` excludes `build/`, `tools/limine/`, `.tmp/`, generated binaries,
images, logs, Python caches, and editor files. Historical evidence includes
physical acceptance and phases 5–8G. Those paths must not be overwritten.
Phase 8H evidence belongs under a new `build/verification/phase8h-*` directory.
Historical runners with fixed output paths must run in an isolated source copy.
No generated image, binary, or large verification log should be staged.

## Accepted test boundary

Primary acceptance: BIOS QEMU q35/TCG, one vCPU, 64/128/256 MiB RAM.
Historical Phase 8G PASS is an input to planning, not current verification.
Physical storage writes are prohibited, including the Patriot scratch device.
Only host mocks and isolated regular-file QEMU disks may receive test writes.
SMP, physical-hardware correctness, and physical mouse-to-screen latency remain
unverified unless separately demonstrated. No Phase 9A work is authorized.

## Initial tools

Clang and LLD resolve under
`C:\Users\quake\AppData\Local\Cosmos\Tools\llvm-tools\bin`.
PowerShell resolves to the bundled Codex runtime. QEMU is not on PATH; the
project's `Get-Qemu` uses an explicit override or Program Files fallback.
The PATH Python executable is a WindowsApps shim; existing tests prefer the
bundled Python runtime. The completed inventory below records the resolved tools.

## Audit order and dependencies

1. CPU entry/return, PMM/VMM, usercopy and ELF loading establish isolation.
2. Scheduler/process teardown, IPC capability ownership, and deferred VFS I/O
   share cancellation and lifetime invariants.
3. Block/DMA bounds underpin FAT32, GPT, SXFS, AHCI, NVMe, USB storage and VirtIO.
4. PCI/ACPI/IRQ setup underpins USB rings, HID input and device removal.
5. Graphics leases, event wakes and process teardown share scheduler ownership.
6. Build variants and initramfs packaging must keep test privileges out of
   production. Correctness precedes performance changes.

Highest-risk review targets are privilege return state, partial allocation
rollback, stale IPC handles/waiters, blocked-I/O cancellation, malformed disk
and USB metadata, and production/test build separation.

## Resolved toolchain inventory

Captured on 2026-10-12 in
`build/verification/phase8h-preparation-20261012-173751-153/toolchain-sha256.json`.
That file contains absolute executable paths, complete version output, SHA256
hashes, and five pinned Limine assets. Individual version-probe outputs are also
retained. Host: Windows 10.0.19045, x64, PowerShell 7.6.5, .NET 10.0.11.

| Tool | Version | Executable SHA256 |
|---|---|---|
| Clang | 22.1.3, LLVM commit e9846648fd6183ee6d8cbdb4502213fcf902a211 | `46C95817EBF1F6A604AB03B2CFBF8D2F4C8C3486C2E063DA70A174FE8464CB2C` |
| LLD | 22.1.3, same LLVM commit | `565D0F676E6A6A401B8B6F28298287747525E87C34233A6B673645523C4CF332` |
| Git | 2.54.0.windows.1 | `81EF35AE005CA9318018D18E3327578CE939FB99FEAAD6B2D7C8AB15F3DE8DB5` |
| PowerShell | 7.6.5 | `362A356CE7F0940EC74F73A8FC2C990A2CC24A38A11C90BBD8ECA947110AD139` |
| Python | 3.12.14 | `D41BAD46673F64E0D02F23797F53F90CCF60F27D6EDA8D86DD2D4BBEAE5A858C` |
| QEMU | 11.0.50 (v11.0.0-12631-g54e84cdc7a) | `B396EB9B669F6282EC60F0D46E6ADDCA8C669992E67A34365BE44CD3CB97C9A7` |
| xorriso | 1.5.8.pl01 | `5DED3B6B2F7A98D6151FD3BD200033500BF136F62BFF1F432BDAEAFFDB9D7052` |

Limine's tracked checkout passed the existing `Assert-Limine` check at pinned
commit `7a9013f305de0bea1f6310e76e7baba30499fef0`. Its `limine.exe` hash is
`D8A8E523E82237B9DBBF52226AA507EBEAC3A85878D8CED7614DE4AC3997B221`.
The inventory includes `limine-bios.sys`, both CD binaries and `BOOTX64.EFI`.
The Limine installer was not executed against any physical disk. These hashes identify
top-level tools and boot assets; they do not attest every loaded host DLL.

## Preparation evidence isolation

The new runner copies current tracked and non-ignored source files, verifies
each copied SHA256, and copies the pinned Limine checkout into a fresh workspace
under its unique Phase 8H evidence directory. Existing runners operate only
there, so fixed historical output names cannot overwrite original evidence.
The original `build/` artifacts are not rebuilt or replaced.

The first preparation attempt, `phase8h-preparation-20261012-173614-650`, failed
before any baseline test: an untyped one-element PowerShell argument value was
splatted as characters during the new runner's version probe. The tools themselves
were healthy. An explicit string-array argument fixed the new runner; this is
not a kernel defect or security-scan finding. The failed attempt and its successful
historical preservation check remain intact.

The succeeding run uses `phase8h-preparation-20261012-173751-153`.
Its manifest records the exact source snapshot used by the tests. Reports written
after that snapshot are documentation only. Final preservation and test outcomes
are recorded in the [stress report](phase8h-stress-report.md).

The supplemental storage invocation uses
`phase8h-preparation-20261012-175541-942`. Its independent source snapshot and
tool inventory preserve the preceding runs. `-StorageBaseline` selects existing
128 MiB NVMe/AHCI guests and 256 MiB SXFS persistence/interruption/ordinary-image
protection guests, each using disposable regular-file images. It does not repeat
the already completed host/Phase 8G chain. Selected cases and unexecuted storage
configurations are recorded in the coverage inventory; outcomes are recorded
separately in the stress report.
