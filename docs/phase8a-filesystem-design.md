# Phase 8A filesystem design

Date: 2026-10-11. The fixture foundation now has isolated kernel/VFS integration
and executed separate-QEMU persistence. Final acceptance and regression scope are
recorded in [phase8a-final-acceptance.md](phase8a-final-acceptance.md).

## Architecture review and decision

The review below records the gaps at the initial fixture milestone. The kernel
integration section explains how the completion change closes them.

The pre-integration `struct filesystem` in `kernel/include/seyrix/vfs.h` supplied
lookup, read, and readdir only. `vfs.c` owns a fixed 64-file pool, one replaceable root,
and the immutable `/initramfs` namespace. Its block mount path specifically calls
`fat32_prepare`; its unmount path specifically releases FAT32. Vnodes contain
copied read-only metadata. Adding a mutation callback alone would not establish
correct writable vnode size updates, stale-handle prevention, filesystem lifetime,
or synchronization with outstanding clients.

`fat32.c` uses bounded chain traversal, cycle detection, a retained device and a
sector scratch buffer. It validates BPB geometry and file/directory chains. It
does not implement FAT updates, allocation, FSInfo maintenance, directory entry
publication, writable handles, or transaction recovery. FAT32 is useful for
interchange, but safe in-place allocation requires coordinating data, FAT copies,
directory entries, and possibly FSInfo. A private journal would complicate
compatibility and recovery; ordinary FAT32 alone does not give these updates a
transaction boundary. The existing read-only implementation remains unchanged.

`block.c` already supplies exact bounded reads/writes, real flush callbacks,
partition translation, retain/release, durability metadata, uncertain-completion
containment and synchronization freezes. Capability flags indicate support, not
write authorization. The Phase 7D physical acceptance grant is tied to a fixed
scratch range and workflow; it is not a filesystem volume grant. Partition flush
affects the parent cache. A future filesystem adapter must retain and exclusively
claim a precise virtual volume before any mutation, handle uncertain results once,
and coordinate device-wide flush and power synchronization. None of those
requirements is bypassed here.

`sync.h` provides atomic spinlocks and IRQ guards. `fs/io.c` serializes a VFS I/O
request and moves disk work to an interrupt-enabled worker when the syscall
caller has interrupts disabled. Holding a spinlock with interrupts disabled
across driver I/O would be unsafe. PMM provides pages, not a general filesystem
heap. The new foundation uses fixed caller-owned storage and an atomic try guard,
which returns BUSY rather than spinning or sleeping through I/O.

`file_syscalls.c` rejects writable opens with ROFS. The current descriptor, read,
seek and shell mount interfaces have no create/truncate/mkdir transaction path.
Existing storage reports and tests establish block behavior and read-only FAT32;
they do not establish writable filesystem consistency. Future integration must
define ABI errors, usercopy ordering, descriptor ownership, writable vnode state,
and mount authorization before adding shell mutation commands.

The selected design is a small purpose-built snapshot filesystem, SXFS version 1,
implemented in freestanding C17. It deliberately favors simple validation and
bounded work over interoperability or capacity. It has no FAT32 compatibility and
no automatic format detection. The first deliverable ran only with explicitly
authorized host memory/file fixtures. The completed adapter also runs in a
dedicated `SEYRIX_PHASE8A` kernel. The normal kernel still excludes SXFS.
Compilation without either build gate fails. Physical scratch authorization
remains separate; there is no user-facing raw-device write interface.

## Version 1 disk format

All integers are explicitly encoded little-endian. Native C struct layout is
never persisted. A volume is exactly 38 sectors of 512 bytes (19,456 bytes).
There is no partition table. Two banks each occupy 19 sectors. Sector 0 of each
bank is its header; the remaining 18 sectors contain a complete snapshot.

The 512-byte header contains:

| Offset | Length | Meaning |
| --- | --- | --- |
| 0 | 8 | ASCII magic `SXFS8A01` |
| 8 | 4 | Version, exactly 1 |
| 12 | 4 | FNV-1a-32 checksum of the complete payload |
| 16 | 8 | Nonzero generation |
| 24 | 4 | FNV-1a-32 header checksum, with this field zeroed |
| 28 | 484 | Reserved, all zero |

The 9,216-byte payload contains sixteen 64-byte entries (1,024 bytes), followed
by sixteen fixed 512-byte data slots (8,192 bytes). Entry number determines the
data slot; there are no allocation chains or disk-controlled pointers.

An entry has type at byte 0 (0 free, 1 regular file, 2 directory), parent index at
byte 1, a zero-padded 32-byte name at bytes 2–33, a 16-bit file size at bytes
34–35, and 28 zero reserved bytes. Entry 0 is the root directory: all bytes other
than its type are zero, and its data slot is zero. Names are case-sensitive,
1–31 printable ASCII bytes without spaces, slash, backslash, colon, `.` or `..`.
All bytes after a name terminator are zero.

Free entries and their data slots must be entirely zero. Directory sizes and
data slots are zero. File sizes are at most 512 bytes, with all bytes after EOF
zero. Parents must be live directories. Validation follows each ancestry for
at most 15 steps, rejects cycles, and rejects duplicate sibling names. Therefore
allocation ownership and free space are implicit in validated entries.

Formatting creates identical generation-1 banks. Later bank-0 generations are
odd; bank-1 generations are even. Both headers and payloads must validate at
mount. Generations must be consecutive, except for identical initial generation-1
banks. Equal later generations, gaps, wrong bank parity, unknown versions, dirty
reserved bytes, and bad checksums fail mounting. The newest bank becomes active.
Generation exhaustion rejects a mutation before disk I/O.

Checksums detect the tested accidental corruption; they are not cryptographic,
cannot exclude collisions, and do not authenticate malicious volumes.

## Operations and resource limits

`sx_init` initializes a caller-owned volume and backend. `sx_exec` performs one
request under an atomic try guard. Backends must implement exact synchronous
sector reads/writes and a real flush, exclusively own the fixture, and set the
explicit fixture authorization flag. A false grant is rejected before any I/O.
The flag is a host test contract, not a hardened kernel capability system.

Supported requests: format, mount, create regular file, mkdir, lookup by parent
and name, read at offset, write at offset, truncate, remove file or empty
directory, sync, and clean unmount. Root cannot be removed. Creating either kind
uses the lowest free entry. Removing an entry clears and reclaims its data slot.
Writes beyond EOF leave a zero-filled gap. Truncate extension exposes zeros;
shrink clears the discarded tail. Reads at or beyond EOF return zero bytes.
Writes are all-or-error and do not silently return a partial count. Zero-length
writes perform no mutation. Nonempty directories cannot be removed.

There are at most 15 non-root objects and 512 bytes per file. Slot reservation
is fixed, including for empty files and directories. Disk-full means object slot
exhaustion, exceeding a file's fixed capacity, or generation exhaustion. There
is no variable extent allocator. Reclaiming a node reclaims its entire reserved
slot; truncating does not enlarge another file's capacity. Node indices are
ephemeral and may be reused after removal; they are not stable VFS handles.

The volume owns two 9,216-byte payload buffers and one 512-byte header buffer,
plus small control state (under 20 KiB). There is no dynamic allocation, disk-sized
buffer, recursion, retry loop, or unbounded metadata traversal. Each mutation
validates and writes a complete bounded snapshot. The only local temporary name
buffer is 32 bytes. Callback buffers and the request must remain valid throughout
the call and must not alias filesystem state. Initialization is not concurrent;
requests on an initialized volume are serialized by the guard.

The explicit result enum distinguishes invalid requests, denied authorization,
I/O failure, corrupt metadata, full volume, missing object, duplicate name, busy
state, and unsupported operation. A write/flush or mount-read error poisons the
session. Further calls return I/O without touching the backend. After abandoning
that object, a new object may validate the durable volume. No speculative repair
or automatic replay occurs.

## Write ordering and crash model

Each successful mutation completes the following sequence on the inactive bank:

1. Write an all-zero invalid header; flush it.
2. Write the complete candidate payload; flush it.
3. Write the checksummed header with the next generation; flush it.
4. Only then publish the candidate as the in-memory active image.

Format runs the same sequence for each bank. Format is explicitly destructive
to the authorized disposable fixture, never implicit in mount. Every successful
mutation already includes its durability barrier. Explicit sync and unmount
perform another real flush; unmount clears mounted state only after success.
Flush success guarantees persistence only under the backend's stated semantics.
The file-backed host test closes a file in one process and reads it in another;
it is not a host power-loss durability test.

Interrupted operations can invalidate the inactive bank. Mount rejects the
entire volume when either bank is invalid, even if the old active bank is intact.
This deliberately sacrifices recovery availability instead of silently selecting
an older state or inventing repairs. When both banks validate, the tests require
the selected state to be exactly old or new. An error after the final header
reaches media may leave a committed operation despite the returned I/O error;
the session stays poisoned, and callers must not retry that mutation blindly.

This is an experimentally verified fail-closed consistency model under the host
fault model, not a full crash-safe filesystem claim. It relies on honest flush
ordering, does not recover a volume rejected after interruption, and does not
address arbitrary DMA corruption, checksum collisions, physical power loss, or
hypervisor storage guarantees.

## Kernel integration and authorization

`Build.ps1 -Phase8A -BootCheckpoint 0` builds the isolated virtual test kernel.
The switch rejects physical acceptance/identity/write workflows and other test
modes. `New-Image.ps1 -Phase8A` explicitly packages the small native acceptance
program. Ordinary builds omit the SXFS core, adapter and acceptance executable.

`sxfs_kernel.c` implements optional VFS callbacks and a block adapter. Authorization
requires the actual modern VirtIO driver instance, PCI `0000:00:06.0`, 512-byte
sectors, exactly 38 sectors, write and real flush support, and a successful
VirtIO GET_ID request matching the 20-byte zero-padded `SEYRIX-SXFS-8A` identifier.
The GET_ID command shares the existing descriptor queue, IRQ completion, bounce
buffer and bounded timeout. Its bounce buffer is cleared before identification:
QEMU can leave padding bytes untouched, so previous payload bytes must not become
identity evidence. No AHCI/NVMe/USB device or alternate VirtIO identifier/slot can
receive an SXFS grant. The serial identifies an explicitly configured test disk;
it is not authentication against a malicious hypervisor that spoofs the profile.

After identity validation the adapter rechecks registry ID under an IRQ guard and
acquires the exclusive whole-root claim. The low-level claim requires no parent,
no descendants, no existing references, no current owner, no outstanding writes,
no uncertainty, and no power freeze. It retains the root until clean unmount.
Partition publication on a claimed root is rejected. A second owner or existing
root/partition mount cannot overlap it. In the Phase8A build, ordinary
`block_write` is disabled for every device; only `block_write_owned` with the
matching claim can submit a filesystem write. Physical-driver roots cannot be
claimed. These checks are additional test-build restrictions; the existing
physical scratch code and ordinary transport policy are unchanged.

The adapter uses existing block read/write/flush calls through the VFS I/O worker.
No disk callback executes while a VFS IRQ guard is held. Device registry changes
and retain/release occur under brief guards. After any failed write/flush, SXFS
is poisoned and retains the claim until reboot. A failed mount with ordinary
corrupt metadata releases its clean provisional claim; a mount-read I/O error
keeps a poisoned claim. There is no automatic format, mount, retry, repair or
forced-unmount escape. A successful explicit format releases its temporary claim;
an independent explicit mount subsequently validates both banks.

## VFS, handles and native ABI

Optional filesystem callbacks now cover write, path changes, vnode refresh,
sync and release. FAT32/initramfs leave them null and remain read-only.
Read/lookup lifecycle counters cover calls across worker sleeps. An exclusive
control flag serializes mutations, format/mount/unmount, sync and power transition
against active readers and other control operations. Conflicts return BUSY.
Critical sections never span disk I/O. This is the current single-BSP scheduler
model, not a claim of SMP or multithreaded-process support.

Each SXFS vnode includes an opaque monotonically issued lifetime token plus its
node index in `data`. Deletion clears the slot; reallocation or remount issues
new tokens. Old vnode copies return BADF instead of following the reused index.
Token exhaustion rejects allocation/mount before I/O. VFS refuses removal of any
object with an open file/directory handle and refuses unmount with any outstanding
descriptor. Successful writes/truncates refresh every open vnode's size; seek
also refreshes metadata. Read-only opens cannot write. Ordinary descriptor numbers
are reusable after close, as before; callers must not treat a reused integer as
an eternal capability. Closed descriptors before reuse return BADF.

The additive native ABI uses OPEN flag 1 for a writable existing file; flag 0
preserves read-only behavior. New syscall numbers 17–21 are filesystem control,
create, mkdir, remove and path truncate. Control operations are explicit format,
mount or sync. Existing mount still selects read-only FAT32; existing unmount
dispatches the active filesystem release callback. Immutable `/initramfs` paths
reject mutations. Filesystem-control format/mount return ROFS in ordinary builds.

Paths are copied byte-by-byte through checked usercopy with the existing 128-byte
bound. Writes copy at most 512 input bytes into a kernel buffer before a single
filesystem transaction; invalid pointers and oversized requests fail before
mutation. Descriptor offsets advance only on success. Existing read usercopy and
directory interfaces are reused. Shell additions are bounded `fsformat`,
`fsmount`, `fssync`, `create`, `mkdir`, `rm`, `put` and `truncate`; all reach VFS
through native syscalls, never filesystem-specific shell access.

## Power and tested persistence

The isolated power request runs through an interrupt-enabled I/O worker. It
acquires the VFS control barrier, refuses mounted or poisoned SXFS, and releases
the barrier on a synchronization refusal. Clean unmount must succeed first.
Existing block-generation synchronization and controller quiescence then run;
successful power transitions keep mutations excluded. This avoids claiming a
generic dirty-page writeback service. Every SXFS mutation already flushes its
complete snapshot, and clean unmount performs a final real flush.

The QEMU suite uses a raw 19,456-byte image with writeback caching. One guest
explicitly formats/mounts, creates a directory/file, verifies contents through
syscalls, syncs/unmounts and requests ACPI shutdown. QEMU exits successfully.
A distinct process boots with the same image and mounts without formatting,
then verifies the original directory/file. Both guest serial logs, commands,
stderr, executable artifacts and image hashes are preserved. Corrupt headers,
payloads and a crafted interrupted-commit invalid-header state are rejected in
separate guests without changing those images. Deterministic write/flush failure
cuts execute the same core and VFS adapter in host fixtures; they are not physical
power-loss or live-QEMU driver-fault experiments.

Remaining design work is outside this small accepted subset: larger files,
variable extents, rename, permissions, repair, generic mount routing, stable
directory iteration under concurrent mutation, and SMP. Phase 8B is not started.
