# Phase 8B engineering report

Date: 2026-10-11. **Status: COMPLETE for the bounded isolated QEMU scope.**
All seven criteria pass. Final evidence belongs to
[final acceptance](phase8b-final-acceptance.md).

## Delivered implementation

`snapshotfs_v2.c` implements explicit v2 format, dynamic sector allocation,
sector-level copy-on-write, persistent sizes/chains/checksums, nested directories,
zero-filled extension, append through offsets, truncate and reclamation. The
format was documented before implementation in
[the design](phase8b-filesystem-design.md). V1 is explicitly rejected by the v2
loader; its core and acceptance build remain available independently.

V2 supports 511 non-root objects, 1 MiB per regular file and exactly 16 MiB of
512-byte sectors. It uses fixed metadata buffers below 470 KiB and sector scratch
storage; neither data occupancy nor caller-controlled file offsets enlarge the
kernel stack. Native write input is copied into a bounded 4096-byte kernel stack
buffer before mutation. The existing worker stacks are 16 pages. Larger files
use repeated native writes. No new syscall numbers or filesystem API were added.
The shell decimal truncate parser now checks uint64 overflow and delegates file
capacity to the filesystem instead of hardcoding the v1 limit.

The shared adapter reads version-specific parent/name/size fields and derives
vnode token masks from the node count. Stable tokens, open-handle deletion and
unmount exclusion, live sizes, read-only descriptor rights and checked usercopy
are retained. Metadata traversal, chain lengths and ownership maps are bounded.
The existing I/O worker executes blocking callbacks with interrupts enabled;
VFS critical sections remain short. FAT32 and initramfs keep null mutation hooks.

`Build.ps1 -Phase8B -BootCheckpoint 0` selects v2 and inherits the isolated Phase8A
safety gate. `New-Image.ps1 -Phase8B` packages the native test. The exact grant
uses GET_ID `SEYRIX-SXFS-8B`, PCI 0000:00:06.0 and 32768x512 geometry. Whole-root
ownership, alias/refcount/uncertainty/power exclusions and matching-owner writes
are unchanged. The old identifier and physical storage drivers cannot authorize
v2. Ordinary builds exclude both cores and deny filesystem control writes.

## Recovery and failure behavior

Before publication, the active snapshot and every sector it owns remain intact.
Allocation preflight reserves replacement sectors without writes. The inactive
header is durably invalidated, replacement data and metadata are written and
flushed, then a checksummed generation header is written and flushed. Only then
does the in-memory active state change. The inactive snapshot may share unchanged
sectors with the active snapshot; within each snapshot every sector has one owner.

Mount validates both snapshots independently, including allocation ownership and
all live data checksums. It selects the newer valid committed state or falls back
to the surviving valid bank. Two valid banks must satisfy the generation rules;
two invalid banks fail closed. Mount does no repair or writes. Any I/O failure
poisons the session and prevents retries. Kernel uncertainty retains the claim
until reboot, including failed mounts with read errors.

## Verification and evidence

The host fixture uses cached and durable byte arrays with before-completion,
after-completion and partial-completion faults. `SxfsV2Host.ps1` compiles Windows
host and freestanding ELF versions with warnings as errors, verifies the production
compile fence, then runs the Python contract. Results are preserved under
`build/verification/phase8b/host-results.json`.

Executed host contracts cover exact 1 MiB binary data, cross-sector updates,
four directory levels, append, sparse zero-filled gaps, truncate, repeated remount,
511 objects, exhaustion, reclamation, invalid names and huge offsets. The 27
write/flush/partial cuts recover exact old or new bytes and prove no retry.
Mount-read and sync/unmount faults poison the session. Independently rechecksummed
fixtures reject version/generation/geometry mismatch, aliases, orphan allocation,
cycles, invalid sizes and pointers. Newer metadata/data damage recovers the older
valid state. Generation exhaustion performs no writes. Filling fifteen 1 MiB
files exercises data exhaustion; delete and truncate release space for reuse.

`SxfsVfsHost.ps1 -Phase8B` executes the real core, adapter, block and VFS code.
It checks ownership/refcounts, aliases, physical denial, interrupt-enabled I/O,
reentrant control exclusion, power exclusion, stale vnode tokens, live sizes,
directory enumeration including parent indices above 255, object exhaustion,
remount and 14 poisoned write/flush cases. Read failures retain poisoned claims;
ordinary corrupt mounts release provisional claims.

`Phase8BQemu.ps1` executes an explicit writer and a distinct reader against the
same raw image, with real kernel/VFS/native syscalls and clean ACPI shutdown.
The acceptance application checks every byte of a deterministic 1 MiB file,
all 256 named objects, four directory levels, enumeration and file sizes. It
also checks pointers, rights, append, truncate, deletion, remount and power refusal.
The reader does no format or mutation. Crafted interrupted-header and damaged
latest-metadata guests recover prior committed data without changing the image.
Negative profiles and unrecoverable volumes are rejected. Logs, stderr, exact
QEMU command arrays, tested ELF/ISO artifacts and SHA256 hashes are retained in
`build/verification/phase8b/`.

The final QEMU run also verifies shell create, 1537-byte zero-filled truncate,
independent FNV1a64 checksum, shrink, put/read and delete. Separate negative
guests reject a wrong identifier, the old Phase8A identifier, the wrong PCI slot,
4096-byte sectors, the wrong capacity, v1 magic and two corrupt banks. Both
recovered guests read the complete 1 MiB file and all named objects; image hashes
remain unchanged. The native FNV1a32 checksum is 1332026821 in writer and reader.

Executed verification commands were `tests/Phase8A.ps1` (full, no skip flag) and
`tests/Phase8B.ps1 -SkipRegression` (final v2 acceptance plus ordinary protection).
The latter skip flag avoids repeating the separately executed full regression;
it is not counted as regression evidence. Both commands exited 0. The full v1
runner executed SnapshotFsHost, SxfsVfsHost, Fat32Host, StorageHost,
PhysicalBlockHost, PowerSyncHost, v1 QEMU, VfsRegression at 64/128/256 MiB,
ordinary-kernel v1 protection, Interactive at 128 MiB, Fat32Qemu and Phase7E.
Scheduler/process/syscall and exact resource-recovery checks are included in
VfsRegression. Phase7E includes BIOS/UEFI power and controller status guests.
Its ephemeral power logs are not claimed as preserved v2 artifacts; its PASS
transcript is retained in `build/verification/phase8a/suite.log`.

The final v2 transcript is `build/verification/phase8b/suite.log`. Production
protection has separate JSON/logs under `production-protection/`. The restored
ordinary `kernel.map` contains no sx_init, sx_exec or sxfs_prepare symbol.
`git diff --check` passed. No skipped, physical, live driver-fault or electrical
power-loss test is counted as PASS.

The full reproducible runner is `tests/Phase8B.ps1`; it invokes the complete
Phase8A regression suite and restores an ordinary protected build even on failure.
`-SkipRegression` intentionally omits those checks and cannot alone establish the
full completion criterion. The final acceptance records actual executed commands.

## Limits and preserved scope

Every metadata commit rewrites 448 sectors. Mount validates all allocated data.
These are bounded costs, not a high-performance or general-purpose filesystem
claim. COW needs temporary free sectors and may return NOSPC before absolute
physical occupancy. Failed operations can have committed despite returning I/O;
callers must restart and inspect, never blindly replay. Checksums are not
cryptographic. Lost or corrupt shared sectors can invalidate both banks.

QEMU interrupted images are crafted fixtures, not live DMA interruption or an
electrical power-loss experiment. Host faults do not establish arbitrary physical
power-loss safety. No physical writes were performed. Phase7D confirmation is
user-supplied context; the optional phase7d-physical-acceptance-complete.md was
absent and historical physical reports were preserved. Existing uncommitted
Phase8A/Phase7D changes were preserved. Phase8C, GUI, networking, package management
and general physical writable filesystems remain outside this work.
