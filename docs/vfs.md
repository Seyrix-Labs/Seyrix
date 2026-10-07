# Phase 5B VFS

Phase7B extends this original interface with explicit FAT32 root mounting,
unmount, a retained `/initramfs` namespace, per-handle FAT32 metadata, and
normalization of repeated separators, trailing separators, `.` and `..`.
The permanent-root and strict caller-path rules below describe Phase5B;
archive validation retains those strict rules. See the current
[Phase7B report](phase7b-report.md) for path and mount lifecycle semantics.

`kernel/fs/vfs.c` has no Limine or archive dependency. A filesystem supplies
lookup and read-at operations through `struct filesystem`. A vnode describes
a stable regular file or directory, its size and its driver. A `struct file`
is one exclusive open instance with its own offset. A process descriptor slot
owns that instance; no pointers appear in the native ABI.

The single root mount is permanent. Drivers own immutable vnode metadata and
backing bytes. The initramfs keeps both for the entire boot. A fixed pool has
64 open instances and no heap or PMM allocations. Open selects a free instance;
close clears it. There are no shared handles or reference counts. Kernel
callers must close their handles even after a failed ELF load. Deferred process
reap closes every remaining descriptor before destroying the process.

Paths are absolute ASCII strings, at most 127 bytes plus NUL. The central parser
accepts `/` as the root directory. It rejects empty and relative paths, `.` and
`..` components, repeated separators, trailing separators, backslashes, spaces,
control characters, non-ASCII bytes and unterminated/overlong paths. No cwd or
chdir is present. Opening a directory returns ISDIR; a regular-file prefix
returns NOTDIR; absent objects return NOENT. Archive parents must be explicit
directories appearing before children. Paths are case-sensitive.

Each process has 32 slots. Slots 0–2 are reserved and empty; slots 3–31 are
allocated lowest-first and reused after close. Lookup checks the full 64-bit
descriptor before indexing. Invalid, closed, and duplicate-close descriptors
return BADF. Exhaustion of either slots or the global pool returns MFILE.
Different processes cannot access each other's slots. Open offsets are independent.

Current execution is single CPU. Production syscall bodies have IF clear and
cannot interleave file mutations. Boot VFS tests and executable loading run
without concurrent VFS clients. These APIs require serialized kernel callers;
future concurrent filesystem clients require synchronization at this boundary.
This phase deliberately supplies one mount, two object kinds and synchronous
read operations. Additional drivers can implement the existing operations;
mount routing, writable storage, caching, permissions and devices are deferred.

`vfs_read_at` serves kernel readers without changing the handle offset. The
ELF loader uses it for bounded header and segment reads. Userspace reads use a
256-byte kernel staging buffer, validate the complete requested destination
range before any modification, then copy chunks through checked user-copy and
advance the offset only for successfully delivered bytes. Failed buffer
validation leaves bytes and offset unchanged. A zero-length read validates its
descriptor but does not inspect its buffer. EOF returns zero for valid buffers.

See [initramfs format](initramfs.md), [ABI](syscalls.md) and
[measured acceptance](phase5b-report.md).

## Phase 5C directory handles

The VFS filesystem interface has a bounded readdir callback. Initramfs enumerates
immediate children in archive record order, excluding deeper descendants. Root
is synthetic; non-root directory identity resolves against validated permanent
vnodes. Ordinary vfs_open still rejects directories. vfs_opendir requires a
directory and allocates a normal pooled file with its own enumeration offset.
read on a directory returns ISDIR. Closing/teardown returns handles to the same
fixed pool, with no allocation and no invalid retained vnode pointers.
