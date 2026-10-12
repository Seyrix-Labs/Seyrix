# Phase 8C final acceptance

Date: 2026-10-11. **Status: COMPLETE for the bounded isolated QEMU scope.**
All seven criteria pass. This does not authorize physical writable mounts or
claim arbitrary power-loss durability or SMP safety.

| Criterion | Status | Executed evidence |
| --- | --- | --- |
| 1. V3 format and scalable allocation | PASS | Explicit v3 geometry/version, immutable radix pages, COW data and changed-byte ownership deltas |
| 2. Capacity and directories | PASS | Exact 64 MiB host/native bytes; 4096 additional host objects and 4096 guest files; 8191 adapter non-root slots; sixteen levels; 256 MiB profile |
| 3. Metadata efficiency | PASS | Create 5 sectors; 4096-byte append 8-9; map-boundary writes 9-10; two flushes per mutation |
| 4. Recovery and corruption | PASS | 42 write/flush cuts, 30 format cuts, eleven mount-read cuts, checksummed invalid structures, newest fallback, shared-damage rejection and full-volume recovery |
| 5. Kernel/VFS and synchronization | PASS | 27 adapter executions, deferred close interleavings, stale token/reference/size tests, native usercopy/rights; worker process ownership and regression deferred teardown |
| 6. Separate-QEMU persistence and regressions | PASS | Writer 25456 / reader 35296, exact checksum 322739653, matching image hashes; three held live process-interruption stages; full Phase8B/8A regressions |
| 7. Physical protection and ordinary build | PASS | Exact new 8C GET_ID/PCI/geometry; old identities and aliases denied; protected hashes unchanged; restored ordinary ISO denies writes and omits all SXFS entry points |

The machine-readable acceptance summary is
`build/verification/phase8c/acceptance.json`. Host and VFS results, guest results,
normal and held-fixture artifacts, images, logs, commands and SHA256 hashes are
retained under the same directory. Prior Phase8A/8B evidence is preserved in
`prior-acceptance/`. See [design](phase8c-filesystem-design.md) and
[complete engineering report](phase8c-report.md) for algorithms, cost bounds,
commands, exact evidence and remaining limitations.

## Executed final commands

Both main runners returned exit code 0:

```powershell
./tests/Phase8B.ps1
./tests/Phase8C.ps1 -SkipRegression
./tests/SxfsV3Host.ps1
./tests/SxfsV3VfsHost.ps1
./tests/Phase7E.ps1 -SkipBuild # stdout captured separately with Tee-Object
git diff --check
```

Phase8B ran without skips and invoked full Phase8A, including VFS/scheduler/
process/native checks at 64/128/256 MiB, shell, FAT32/storage/physical guards and
BIOS/UEFI power. Its transcript is `regression-full.log`. Phase8C's skip avoids
repeating those already executed regressions; it is not independent regression
evidence. `suite.log` records final v3 host/adapter/build/QEMU/live checks and
restoration; ordinary protection has separate results/logs. Supplemental host
checks are preserved in `supplemental-host.log`, and all adapter executions are
recorded in `vfs-results.json`.

Host counters measure actual sector writes and flushes. Full-volume mount reads
1048536 sectors, below its two-volume bound. Core storage is 1549528 bytes,
plus the adapter vnode cache; compiler stack-usage output is retained. No
capacity target was reduced, and no skipped test counts as PASS.

## Persistence, live interruption and protection

Writer and reader image SHA256:
`f1bf9e04f6172315b389f511c80654ff044398560794e5f74171d4b91162e178`.
Tested isolated ISO SHA256:
`4d46d1c94d606a72ee743dc4a4eee5c4945a2bef631d782702693523e2d008e8`.
Restored protected ordinary ISO SHA256:
`aa56e8d469b91ccb7017f1e41929ff929339b7ec59a741a46dced051d281a13a`.

Live interrupted writer/recovery pairs are 16948/12480, 27996/15816 and
33700/30292. Kernel markers identify a held point after page writes/before flush,
after that flush/before commit write, and after commit write/before final flush.
Forced host termination interrupts a live QEMU process at each observed point.
Fresh readers recover old, old and new bytes respectively, without image writes.
Crafted-corruption guests are separate tests and are not counted as live cuts.

All destructive tests use disposable virtual images. No raw physical disk handle,
physical writable filesystem, electrical power-loss test or arbitrary in-flight
DMA interruption was executed. Shared-page corruption may invalidate both
snapshots; checksums are noncryptographic and COW requires headroom. The profile
remains experimental and ordinary builds remain protected. Work stops before
Phase8D or broader OS subsystems.

PowerShell transcripts omit some native child stdout. The completed power
runner was repeated without rebuilding, with all streams captured through
Tee-Object in `build/verification/phase8c/power-regression.log`. Its BIOS/UEFI
reset/shutdown and storage-status PASS results are retained there. The existing
power runner deletes its temporary individual guest files; those files are not
claimed as preserved Phase8C artifacts. Primary SXFS and live-interruption
guests retain their images, commands, serial/stderr logs and hashes.
