# Phase 8C engineering report

Date: 2026-10-11. **Status: COMPLETE for the bounded isolated QEMU scope.**
All seven criteria pass. Evidence is retained and cross-checked in
`build/verification/phase8c/acceptance.json`; see
[final acceptance](phase8c-final-acceptance.md). No physical writable filesystem
or arbitrary power-loss guarantee is authorized or claimed.

## Delivered implementation

SXFS v3 uses immutable sector pages, three-level radix maps and two checksummed
commit records. The architecture was documented before implementation. Its exact
layout, ownership, compatibility and recovery rules are in
[the design](phase8c-filesystem-design.md). No balancing, replay, automatic repair
or on-disk free-space table is required. Format is explicit and v1/v2 magic or
version is rejected; old cores remain independently buildable.

The isolated profile is exactly 524288 sectors of 512 bytes (256 MiB), 8192 inode
slots including root, and 67108864 bytes per regular file. Host and native tests
exercise exact 64 MiB files, at least 4096 objects and sixteen directory levels.
Sparse extension uses absent references as zero data. Writes replace only touched
data and metadata paths. Truncate prunes suffix subtrees and zeroes retained EOF
padding; deletion and subsequent commits reclaim unreachable allocation.

There is no disk-sized kernel buffer. The measured core volume object is
1549528 bytes, including independent inode summaries for both mount candidates,
three ownership bitmaps, bounded ownership deltas, thirty-two staged pages and
thirty-two cached pages. The adapter additionally holds 8192 vnodes. User writes
remain bounded copied requests of at most 4096 bytes; larger files use repeated
calls. VFS/native sizes and offsets already use 64-bit values; the adapter/core
now compile-check the target request width. The existing 128-byte path limit is
retained; sixteen short components fit. No unrelated ABI or POSIX expansion.

## Publication, recovery and costs

Preflight reserves pages outside the union of both retained snapshots. It does
no writes; ENOSPC rolls back candidate ownership changes. Immutable page writes
precede a flush, then the inactive commit record is written and flushed. Only
then are active metadata and caches published. A failed write/flush poisons the
session; its result may be uncertain and is never blindly replayed. A poisoned
adapter retains exclusive ownership until reboot.

Mount validates each record, inode tree and file data independently, including
checksums, tail zeros, page roles/owners, bounds, cycles, duplicate ownership,
parents, names and generations. It selects the newest valid consecutive commit
or the one surviving snapshot. Read callback failures poison rather than being
treated as ordinary corruption. Unreachable arena bytes from incomplete COW are
free; committed traversal never exposes them. Both invalid snapshots fail closed.
Mount performs no repair or writes. Shared-page corruption can invalidate both.

Ordinary commits update touched ownership bytes and reconcile the previous
transaction's delta, rather than cloning a volume bitmap. Directory operations
scan at most 8192 cached summaries. File map depth is exactly three. Allocation
can scan up to 524286 arena sectors when space is scarce. Large truncate/delete,
reconciliation of their prior deltas, and initial recovery reconciliation are
explicit maintenance costs. Retaining two snapshots requires COW headroom, so
ENOSPC can occur before physical occupancy reaches 100 percent.

Actual host callback measurements count sectors, not calls:

| Operation | Metadata sectors | Data sectors | Flushes |
| --- | ---: | ---: | ---: |
| Empty file create | 5 | 0 | 2 |
| Aligned 4096-byte append | 8 | 8 | 2 |
| 4096-byte append crossing leaf | 9 | 8 | 2 |
| Three-byte sparse write crossing leaf | 9 | 2 | 2 |
| Three-byte write crossing middle map | 10 | 2 | 2 |

All measured normal metadata counts are below 32. Staging is bounded to thirty-two
pages, including data, plus the commit sector; a 4096-byte unaligned request can
touch at most nine data sectors. Flushes are mandatory durability barriers, not
metadata writes. Format/recovery/maintenance costs are reported separately.

Full-volume recovery measured 1048536 sector-read callbacks, below the two-volume
bound of 1048576. The latest host run took approximately 0.53 seconds for that
mount; this is a host fixture measurement, not a QEMU boot-time guarantee.
The exact 64 MiB host file SHA256 is
`4b3245de1cfa433eaa9ad7c6b3dc42bb8328d152b90315991fbf27643f953656`.
Freestanding compiler stack-usage output is retained as sxfs_v3_stack.su:
fixed three-level inode/file walks use 1096/1112-byte frames, with a 1144-byte
core entry frame. Core traversal fits below 9 KiB including its nested frames;
driver stacks are separate additional call frames. Workers have 64 KiB stacks.

## Lifecycle and synchronization

VFS pins file slots across read/write/seek/enumeration and defers reuse after
close until active operations finish. Seek now acquires the lifecycle reader
barrier; readdir refreshes the vnode token. Mutations exclude readers and other
mutations; callers receive BUSY for overlapping work. Vnode tokens reject deleted,
reused and remounted objects; active descriptors prevent deletion and unmount.
Only the affected vnode changes after a mutation, rather than rescanning all
8192 vnodes on every append. Open sizes refresh after successful mutation.

Native callers retain interrupts-clear usercopy and descriptor handling, while
io.c performs disk callbacks in an interrupt-enabled kernel worker. The owning
process now has an I/O reference while the worker uses its blocked syscall stack.
Termination/cancellation defers teardown through that reference; the completed
syscall unwinds guards before applying pending termination. Regression tests prove
deferred process reaping and exact PMM recovery. No sleeping spinlock or SMP
safety is claimed; the supported concurrency model is the existing single CPU.
Power uses the same control barrier and requires clean unmount; mounted or poisoned
SXFS refuses a transition.

The real VFS/adapter fixture passes 27 executions: five ordinary/negative/lifecycle
modes plus 22 write/flush cuts. Its deterministic close/read and close/write
interleavings prove slot retention, unmount/power exclusion and seek/mutation
rejection. Tests also cover stale vnodes, live sizes, descriptor rights, high
inode-parent indices, object exhaustion, remount, root ownership and aliases.

## Host fault and corruption evidence

The cached/durable disposable fixture executes 42 before/after/partial write/flush
cuts and 30 interrupted-format cuts. Mutation recovery returns exact old or new
bytes; interrupted initial format returns a valid empty volume or rejects mount.
Eleven failed mount-read locations and sync/unmount failures poison without retry.
Newest commit/private-data damage falls back; shared-data damage rejects both
snapshots without writes. Independently rechecksummed cases reject version,
geometry, fanout, depth, reserved fields, nonconsecutive generations, pointers,
page-owner mismatches, duplicate inode/data ownership, invalid names/parents,
cycles and nonzero EOF padding. V1/v2 format magic is rejected without migration.
Generation exhaustion and oversized/invalid requests reject before mutation.

Capacity tests write and read every byte of an exact 64 MiB deterministic file,
remount 4096 additional objects and sixteen nested directories, cross radix
boundaries, exercise sparse extension/shrink/extend zeros, delete/reuse and fill
the complete 256 MiB profile until ENOSPC. Full-volume remount and subsequent
reclamation pass. These tests create no physical-device handles.

## Native QEMU evidence

The final writer PID is 25456 and reader PID 35296: separate QEMU processes,
one vCPU, Q35/TCG, 256 MiB RAM and a dedicated modern VirtIO writeback image.
Writer explicitly formats, writes every byte of the 64 MiB file and creates
4096 named empty objects plus sixteen directory levels through native syscalls.
Both guests verify every byte, file sizes, the directory and all named objects.
Native checksum is 322739653 in both. The reader does not format or mutate.
Sync, unmount, clean ACPI shutdown and mounted-volume power refusal pass.

Separate crafted guests reject missing media, wrong identity, both old 8A/8B
identities, wrong PCI slot, wrong sector size/capacity, old v1 magic and two bad
commit records. Interrupted-latest and corrupted-latest-metadata fixtures recover
prior committed contents without changing their images. Crafted corruption is
not counted as live interruption.

```text
Writer and reader image SHA256:
f1bf9e04f6172315b389f511c80654ff044398560794e5f74171d4b91162e178
Tested normal isolated ISO SHA256:
4d46d1c94d606a72ee743dc4a4eee5c4945a2bef631d782702693523e2d008e8
Unchanged protected SATA and alternate-VirtIO image SHA256:
a6d72ac7690f53be6ae46ba88506bd97302a093f7108472bd9efc3cefda06484
Unchanged protected NVMe and USB image SHA256:
080acf35a507ac9849cfcba47dc2ad83e01b75663a516279c8b9d243b719643e
```

All three controlled live interruption stages pass. Each fixture logs its exact
commit generation/stage and yields before the next durability step; the host
forcibly terminates that live QEMU process. Separate normal guests recover old
bytes in stages 1/2 and new bytes in stage 3. Recovery neither formats nor changes
the image. These are executed live process-interruption tests, distinct from
crafted corruption and host fault injection.

| Stage | Writer PID | Recovery PID | Recovered bytes |
| --- | ---: | ---: | --- |
| After page writes, before first flush | 16948 | 12480 | old-live |
| After first flush, before commit write | 27996 | 15816 | old-live |
| After commit write, before final flush | 33700 | 30292 | new-live |

Stages 1/2 image SHA256:
`9ee78cd4918bd62deae2428675936771e2343b0af848e50bf094f9751f64307b`.
Stage 3 image SHA256:
`2df86a7a0022e8ffd84adc805fd59bc28c5395362f2cc2246c9dbff7688551b4`.
Images, marker logs, command arrays, fixture ELF/ISO and per-stage result JSON
are preserved under live/. This does not test arbitrary in-flight DMA cuts or
physical electrical failure.

The restored ordinary kernel rejects format/mount/create/write, preserves all
five virtual image hashes and contains none of the SXFS core/adapter/owned-write/
interruption symbols in its link map. Its tested ISO SHA256 is
`aa56e8d469b91ccb7017f1e41929ff929339b7ec59a741a46dced051d281a13a`.
The final workspace image matches this hash.

## Authorization and regression scope

The new exact zero-padded GET_ID is SEYRIX-SXFS-8C, PCI 0000:00:06.0, 524288x512.
Grant validation precedes exclusive whole-root ownership and rechecks registry
identity. Aliases, references, uncertain completion and power freezes block claims.
Physical drivers and Phase7D scratch grants cannot authorize SXFS. Build switches
reject mixed format versions and physical/test combinations. Production excludes
all SXFS cores, the adapter and owned-write APIs.

Full Phase8B.ps1 ran without skip flags and invoked full Phase8A.ps1. It passed
v1/v2 core/adapter host and QEMU contracts; FAT32, storage, physical guards and
power host checks; VFS/scheduler/process/native regressions at 64/128/256 MiB;
keyboard-driven shell with exact PMM recovery; NVMe/GPT/FAT32 shell mount/read/
checksum/recovery; BIOS/UEFI reset/shutdown and clean multi-backend status; and
ordinary v1/v2 protection. Prior acceptance artifacts were copied before these
runners refreshed their standard paths. Physical media were not written.

Executed main commands:

```powershell
./tests/Phase8B.ps1
./tests/Phase8C.ps1 -SkipRegression
./tests/SxfsV3Host.ps1
./tests/SxfsV3VfsHost.ps1
./tests/Phase7E.ps1 -SkipBuild # stdout captured separately with Tee-Object
git diff --check
```

Both main commands exited 0. The Phase8C skip flag avoids repeating the
separately completed full Phase8B/8A regressions; it does not itself establish
regression acceptance. Initial standalone host/build/QEMU runs are exploratory
milestones, while the final suite tests the completed delta/lifetime code.
A supplemental host run verifies the added malformed parent/cycle/name/EOF and
old-format cases; a supplemental adapter run records all 27 cases as JSON.
A supplemental host run verifies the added malformed parent/cycle/name/EOF and
old-format cases; a supplemental adapter run records all 27 cases as JSON.
Failed intermediate link/test-harness attempts are not counted as PASS. A missing
freestanding memset link and a cumulative rather than per-operation counter
assertion were corrected before acceptance. Close/read scheduling was moved to
the worker boundary to exercise a cache-independent lifetime interleaving. A missing
freestanding memset link and a cumulative rather than per-operation counter
assertion were corrected before acceptance. Close/read scheduling was moved to
the worker boundary to exercise a cache-independent lifetime interleaving.

Artifacts reside under build/verification/phase8c: host-results.json,
vfs-results.json, results.json, suite.log, supplemental-host.log,
regression-host.log, regression-full.log, normal artifacts, QEMU images,
serial/stderr and command JSON. live/ retains stage fixture artifacts and separate
interruption/recovery images/logs/results. The runner now records a compact
prior-acceptance-manifest.json by default; use -SnapshotPriorEvidence only when a
full copy of Phase8A/8B outputs is specifically needed. Earlier uncommitted work
and historical reports were retained.

## Remaining scope limits

The profile is a bounded isolated QEMU filesystem, not a general production or
physical writable filesystem. Maximum regular file size is 64 MiB, writes are
at most 4096 bytes per call, path length remains 128 bytes and inode count is
8192 including root. Allocation scans and maintenance work can be large. Mount
validates all reachable live data in both snapshots. COW needs headroom.
Checksums are noncryptographic and shared-page damage can destroy both snapshots.
No rename, automatic repair, migration, arbitrary live DMA cuts, physical
power-loss durability or SMP claim. Controlled QEMU process termination tests do
not establish electrical power-loss guarantees. No Phase8D/GUI/network/Wine/
package-management work was started.

PowerShell transcripts omit some native child stdout. The completed power
runner was repeated without rebuilding, with all streams captured through
Tee-Object in `build/verification/phase8c/power-regression.log`. Its BIOS/UEFI
reset/shutdown and storage-status PASS results are retained there. The existing
power runner deletes its temporary individual guest files; those files are not
claimed as preserved Phase8C artifacts. Primary SXFS and live-interruption
guests retain their images, commands, serial/stderr logs and hashes.
