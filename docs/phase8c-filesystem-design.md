# Phase 8C filesystem design

Date: 2026-10-11. The architecture decision was recorded before implementation.
This document now describes the implemented v3 format. Executed evidence belongs
to the report and final acceptance; design budgets alone do not establish PASS.

## Inspected implementation

Reviewed the Phase8B design, report and final acceptance, Phase8A final
acceptance and roadmap, plus snapshotfs_v2.c, snapshotfs.h, sxfs_kernel.c,
vfs.c, io.c, fd.c, file_syscalls.c, syscall.c, block.c, virtio_block.c,
power.c and the host/build runners. No AGENTS.md was found in the repository.
The checkout already contains uncommitted Phase8A/8B changes; preserve them.

V2 stores 512 64-byte inodes, volume-wide u16 links and u32 checksums in
229376-byte snapshots. finish() writes 448 metadata sectors plus a commit
sector; begin() writes an invalidation sector. Thus the source predicts 450
metadata-sector writes per mutation, not counting data. This count is a source
inspection result, not a new instrumented measurement. Widening the links alone
would enlarge volume-wide buffers and retain linear chain traversal and commits.

VFS callback offsets, vnode sizes, file offsets and native seek are already
64-bit. The core request uses size_t, which is 64-bit in the target x86-64 ABI.
Add a compile-time width check to the v3 adapter rather than silently narrowing.
The 128-byte path limit permits sixteen short components, but not sixteen
maximum-length names. Preserve and document that path limit unless tests prove
an interface extension necessary. Native writes currently copy at most 4096
bytes in Phase8B; v3 must retain bounded copies and explicit oversize rejection.

## Architecture decision

Choose immutable sector pages with fixed-depth radix maps and two checksummed
commit records: an incremental COW snapshot. This avoids balancing algorithms,
journal replay, disk-wide allocation-table writes and linked-file traversal.

| Alternative | Assessment |
| --- | --- |
| COW B-tree/extents | Efficient contiguous files, but splitting, merging and fragmented extent bounds add implementation and validation complexity |
| Bounded redo journal | Small updates, but checkpoint/replay ordering, journal wrap, data COW ownership and damaged-latest-commit fallback need additional protocols |
| Incremental COW radix snapshots | Fixed traversal depth, one publication point, reconstruction of free space and no balancing or replay; selected |
| Larger v2 tables | Keeps whole-volume buffers, whole-snapshot writes and linear chain traversal; fails primary efficiency objective |

## Limits and compatibility

Initial authorization profile: exactly 524288 logical sectors of 512 bytes
(256 MiB), modern VirtIO GET_ID exactly zero-padded SEYRIX-SXFS-8C, PCI
0000:00:06.0. Support 8192 inode slots including root (8191 non-root objects),
at least sixteen directory levels and regular files up to exactly 67108864
bytes. These are format bounds, never inferred from untrusted disk values.
Use u64 file sizes/generations and u32 sector pointers. Reject arithmetic overflow
before callbacks. There is no migration, implicit format or v1/v2 reinterpretation.

Separate Phase8C build selection rejects combinations with Phase8A/8B and
physical/scratch write profiles. Ordinary builds must exclude all SXFS variants.
Existing Phase8A/8B remain independently buildable with their exact grants.
Block claims enforce v3 geometry as well as driver identity; transport
identity, registry recheck, root ownership and absence of aliases remain mandatory.

## Intended on-disk encoding

Integers are little-endian, serialized explicitly; no C struct is persisted.
Sectors 0 and 1 are commit records. All remaining sectors are an arena for
immutable inode, map and data pages. There is no persistent free-space bitmap.
Every non-null reference is (sector:u32, checksum:u32); null is two zero words.
Use the existing documented noncryptographic checksum policy, including an
explicit zeroed checksum field for self-checksummed records.

Commit sector fields:

| Offset | Encoding |
| --- | --- |
| 0 | magic SXFS8C03, 8 bytes |
| 8 | format version u32 = 3 |
| 12 | self-checksum u32 |
| 16 | generation u64, nonzero |
| 24 | sector count u32 = 524288 |
| 28 | logical sector size u32 = 512 |
| 32 | inode slot count u32 = 8192 |
| 36 | map fanout u32 = 60 |
| 40 | max file bytes u64 = 67108864 |
| 48 | inode-map root reference, 8 bytes |
| 56 | map depth u32 = 3 |
| 60 | reserved zero bytes through sector end |

Odd generations use sector 0; even generations sector 1. Explicit format first
invalidates both records and flushes, then constructs root inode and map pages,
flushes, publishes generation 1 only in sector 0 and flushes. Interrupted format
may leave no mountable volume; no atomic preservation of a reformatted volume
is promised. A freshly formatted second commit record is zero/invalid.

Map pages have a 32-byte header followed by sixty 8-byte references. Header:
magic SXM3 (4), kind u32 (inode map or file map), level u32 (0 leaf, 1 or 2),
owner u32 (0 for inode map, inode index for file map), logical base u32,
reserved zero bytes 20..31. Logical coverage is fixed by level/base, never by
arbitrary on-disk lengths. At level 0 each reference identifies an inode page
or file data sector; higher levels reference map pages of the same kind/owner.
All-zero maps are represented by null references. 60^3 = 216000 references
cover both 8192 inode slots and 131072 sectors per maximum file. References
beyond each format bound must be null. Reject mismatched page kind, owner,
level/base, checksums, reserved bytes and out-of-range pointers.

Inode sectors: type u32 at 0 (file=1, directory=2), parent u32 at 4,
zero-padded name[32] at 8, size u64 at 40, file-map root reference at 48;
bytes 56..511 zero. Root index 0 is directory, parent 0, empty name, zero size
and null file map. Directories have zero size/null file map. Missing inode slots
are null references. Names retain v2 restrictions. Ancestry must terminate at
root within 8192 steps, with live directory parents; reject cycles and duplicate
sibling names. No rename is included in this initial design.

## Allocation and mutation

Mount reconstructs allocation from reachable pages in each valid snapshot.
A sector has exactly one owner within a snapshot; sharing is permitted between
snapshots only. Include map/inode/data pages in ownership checks. Reject cycles,
duplicate references, inode/data aliases and references to commit sectors.
Unreachable arena bytes are free, even if nonzero: failed COW writes may leave
garbage. Do not treat those bytes as orphaned committed allocation.

Reserve pages using the union of both retained snapshots and transaction
reservations. Never overwrite pages reachable from either retained commit.
Use a rotating allocation cursor; document a worst-case whole-arena bitmap scan
on exhaustion. ENOSPC preflight performs no writes and preserves mounted state.
Keeping both snapshots requires spare capacity and can produce ENOSPC before
physical occupancy reaches 100 percent. No hidden emergency reserve may lower
the required capacity targets.

Overwrite only touched data sectors into new pages; update only affected map
paths, inode sector and inode-map path. Coalesce shared ancestors within a
transaction. Missing file-map references read as zeros, implementing sparse
extension without allocating every gap. Shrink drops unreachable suffixes and
COW-zeroes the retained partial EOF sector. Removed bytes must remain zero on
later extension. Delete requires no open references and an empty directory.
Reclamation becomes eligible when a page is absent from both retained roots.
Large truncate/delete may traverse a file subtree; document these bounded
maintenance costs separately from ordinary append/update work.

Directory lookup/enumeration scans at most 8192 cached inode summaries; ancestry
checks are explicitly inode-count-bounded. No recursion follows disk pointers.
Vnode generations remain volatile lifetime tokens and must reject slot reuse
and remount; reject token exhaustion before any mutation.

## Publication and recovery

1. Preflight and reserve every changed page; generation overflow rejects before I/O.
2. Write immutable data and metadata pages, then flush.
3. Overwrite the inactive checksummed commit record, then flush.
4. Publish the new active root and cache only after successful final flush.

No inactive-record invalidation is needed per ordinary transaction because new
pages do not overwrite either retained snapshot. A partial commit sector fails
checksum; the untouched active record remains available. An uncertain callback
poisons the session and retains exclusive ownership until reboot. Never blindly
retry a mutation; a failed final flush may have durably committed the new state.

Mount validates each record/tree/data set independently, without writes or
repair. Callback read failure poisons and aborts rather than masquerading as
corruption. One surviving structurally valid snapshot is mountable. Two valid
records must be consecutive with correct parity; otherwise fail closed. Select
the greater generation only after full validation. Two invalid snapshots reject.
Shared-page damage can invalidate both: fallback is not protection against all
media corruption. Uncommitted pages are never traversed by readers.

## Work, memory and amplification budgets

A one-sector append changing one file-map path needs at most three file-map
pages, one inode page, three inode-map pages and one commit sector: eight
metadata-sector writes and two flushes. Boundary-crossing 4096-byte writes can
change multiple leaf paths; coalescing must keep normal cases below 32 metadata
writes. Measured results in host-results.json distinguish sector counts from callbacks.
The measurements, rather than this design calculation, establish amplification.
Sparse create/update has no volume-wide persisted allocation update.

Memory is fixed and bounded: three 64 KiB ownership bitmaps, two 512 KiB inode
summary buffers for independent mount validation, two u16 arrays of at most
65536 changed ownership-byte indices, an 8 KiB change bitmap, thirty-two cached
512-byte pages and thirty-two staged pages. The measured core volume struct is
1549528 bytes; the adapter additionally stores 8192 vnodes. No volume-sized
byte buffer or file-sized kernel buffer. Radix recursion is fixed at three
levels; transaction/page arrays are volume storage, not kernel-stack allocations.
Reads/writes transfer at most 4096 copied user bytes per native operation.
File-map data pages use per-reference checksums, without a disk-wide checksum table. Mount scans reachable sectors in both snapshots,
including file checksums, bounded by two volume traversals and fixed-depth maps.
It is deliberately not constant-time recovery. Record measured full-volume
recovery time and maximum reads; malformed inputs cannot exceed traversal bounds.

## Synchronization findings and required work

io.c runs disk operations in an interrupt-enabled worker for native callers.
vfs.c briefly guards its reader/control counters with IRQ save/restore; mutations
and power exclusion use the same control barrier. Core atomic_flag rejects
reentry; it is not a spin-wait around blocking I/O.

The audit found that vfs_close previously cleared slots without active-operation
ownership and seek bypassed the reader barrier. VFS now pins slots across read,
write, seek and enumeration, defers reuse after close until operation completion,
and guards seek with the same lifecycle barrier. Reentrant close/read and
close/write fixture schedules verify deferred slots, unmount and power exclusion,
and seek/mutation rejection. Calls entering after close reject the closing slot.

io.c now retains the owning process while a worker uses its blocked syscall stack.
process_terminate and scheduler cancellation defer teardown through that reference;
the completed syscall unwinds VFS guards before pending termination is applied.
The regression process test proves deferred termination/reaping and exact PMM
recovery. There is no new user threading API and no SMP claim.

Ownership publication uses deltas: candidate bits remain the active snapshot
between transactions. Only touched bitmap bytes are recorded and copied into
the inactive bank at publication; the previous transaction's delta reconciles
its older allocation state. Preflight failure rolls back only touched bytes.
Mount reconstructs both full ownership maps and their difference; create/append
never scans or copies the whole map. Allocation may scan the arena on exhaustion.
Large shrink/delete traverses retired subtrees and records a larger delta; the
next publication reconciles that maintenance delta. The first publication after
fallback may also reconcile a recovery-sized delta. These are explicit recovery
and maintenance costs, not an ordinary append complexity claim.

The core's 4096-byte write cap bounds staged data and map paths at 32 pages.
An unaligned write covers at most nine data sectors; map ancestors are shared
within one transaction. Larger files are constructed through repeated writes.
Zero-length write does not publish. Sparse extension changes only the inode
and inode-map path. Directory scans are bounded by the fixed 8192 inode slots.

## Verification contract

Implement v3 host and adapter fixtures, native guest app and isolated build/image
runners. Verify exact 64 MiB bytes, at least 4096 non-root objects, sixteen levels,
256 MiB geometry, cross-map boundaries, sparse/truncate/reclamation, full-volume
recovery, all preflight bounds and measured metadata writes. Inject before,
after and partial completion at every write/flush event and independent mount
reads. Craft independently rechecksummed ownership, geometry, generation,
reserved-byte, root, extent/reference and checksum corruptions.

Run writer and separate reader QEMU through native VFS, retain images, command
arrays, process IDs, serial/stderr logs and SHA256 hashes. Reader must neither
format nor mutate. Test old identities, wrong PCI/geometry and ordinary build
rejection without image changes. Preserve prior Phase8A/8B evidence. Run all
relevant existing filesystem/storage/scheduler/process/syscall/shell/power suites.
Live QEMU interruption needs an observed driver/flush milestone before a
controlled termination; crafted images do not count. Physical electrical
power-loss testing and physical writable mounts remain outside authorization.

## Controlled live interruption instrumentation

Build.ps1 -Phase8CInterruptionStage 1/2/3 is legal only with Phase8C. The
fixture logs generation and stage then yields indefinitely with interrupts
enabled, after the relevant write completion and before the next durability
step. Stage 1 is after staged page writes/before the first flush; stage 2 is
after that flush/before commit write; stage 3 is after commit write/before the
final flush. A host forcibly terminates the live QEMU process after observing
the HOLD marker. Fresh normal guests mount the same image without format or
repair. Stages 1/2 require the old bytes; stage 3 permits exact old or new bytes.
This is a controlled live process-interruption model, not arbitrary DMA cuts,
QEMU electrical emulation or physical power-loss evidence. Ordinary Phase8C
and production builds contain no held-commit fixture.
