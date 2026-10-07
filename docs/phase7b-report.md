# Phase 7B — read-only VFS and FAT32

## Architecture and interfaces

The existing VFS, initramfs, process descriptors and native file ABI remain the
file API. `kernel/fs/fat32.c` implements the same lookup/read/readdir callbacks
as initramfs. Its only disk dependency is `block_read`; it has no NVMe, DMA,
GPT-parser or controller knowledge. A GPT child device performs the existing
partition LBA translation before forwarding to its parent NVMe namespace.

`vfs_register` records up to four named static drivers. `vfs_mount` establishes
the boot initramfs root. `vfs_mount_block(device, "/")` explicitly probes FAT32
on an already registered device. `vfs_root` returns the active root and
`vfs_unmount` restores initramfs. This phase supports one FAT32 mount at `/`;
there is no automatic disk mounting or general mount tree.

The unchanged `filesystem` callbacks provide lookup, arbitrary-offset reads
and indexed directory enumeration. `vnode` carries filesystem identity, private
metadata, byte size and directory type. VFS supplies open/opendir, read_at,
seek, close and readdir. FAT32 encodes the starting cluster in vnode private
metadata; each open handle copies its vnode. Initramfs retains its stable node
identity because its directory enumerator uses that identity.

The existing open/read/seek/close/opendir/readdir syscalls and descriptor table
carry all FAT32 operations. Additive syscall 14 handles mount/unmount; ABI
version remains 1 and existing syscall numbers/layouts remain unchanged.
`stat` is the shell's existing `info` operation with an alias: files report
size via seek-to-end; directories enumerate names, types and sizes.

## Disk I/O execution and lifecycle

Native syscalls enter with IF clear and active syscall GS. NVMe reads require
an interrupt-enabled ordinary kernel thread and may sleep. `kernel/fs/io.c`
serializes filesystem disk operations and moves only driver callbacks to a
temporary kernel worker. The caller blocks with the existing
`arch_syscall_block` GS convention. Usercopy, descriptor mutation and file
position updates stay in the caller. Worker completion publishes its result
and wakes the waiter with interrupts disabled before terminating. The waiter
reaps the worker before returning. Worker creation failure returns NOMEM;
concurrent disk operations return BUSY. Interrupt-enabled kernel callers use
the same serialization gate and execute directly.

Mount validation completes before changing the root. Failure clears provisional
volume state and leaves initramfs and GPT/device registrations intact. Success
retains the block device; unregister refuses a retained device. Parent removal
already refuses live partition children. NVMe shutdown defers while any mounted
block device is retained. Unmount refuses open handles, in-progress lookups or
mount operations; success restores initramfs and releases the device reference.
Mount and VFS control calls follow the existing single-BSP control-thread model.

The 64-handle pool and 32-descriptor process limit are preserved. Failed opens
consume no handle; close returns the slot; process termination closes all
descriptors through existing fd_cleanup. No disk-controlled allocation occurs.
The FAT32 volume, one 4096-byte sector buffer and temporary lookup node are
static. There is no filesystem DMA allocation or page cache. Each disk
operation allocates only the scheduler's fixed worker stack, then releases it.

## Path semantics

Absolute paths are bounded to 127 bytes plus NUL. Normalization supports `/`,
repeated separators, trailing separators, `.` and lexical `..`; parent traversal
clamps at root. Backslash, colon, control bytes, non-ASCII bytes and unterminated
or overflowing paths are rejected. Components cannot exceed the path bound.
Normalization occurs before lookup; filesystem callbacks receive canonical
paths. The immutable archive validator still requires canonical archive names.

After a disk is mounted, `/` and normal absolute file paths refer to FAT32.
`/initramfs` remains an explicit boot/archive namespace. Its parent traversal
clamps at that namespace root. For example `/initramfs/../etc/seyrix-release`
still resolves inside initramfs. Boot executables remain available at
`/initramfs/bin/...`; bare shell executable names continue to resolve under
the current root's `/bin`. There is no current-directory state, symlink support
or recursive directory walk. FAT32 lookup folds ASCII letter case.

## FAT32 validation

The reader requires matching BPB and underlying logical sector sizes of 512
or 4096 bytes. Other size mappings are unsupported. It checks the boot signature,
power-of-two sectors per cluster (1–128, at most 32 KiB per cluster), nonzero
reserved region, one or two FATs, FAT32-only BPB fields and version, flags and
active FAT index, FSInfo/backup sector bounds, total sectors within the parent,
and widened arithmetic for every derived region.

Cluster count must be FAT32 (at least 65525 and below reserved cluster values).
The selected FAT must hold every cluster entry. Root cluster and reserved FAT
entries/media descriptor are validated. FSInfo and backup boot contents are
not used. With mirroring enabled FAT 0 is used; with mirroring disabled the
validated active index is used. Mirror agreement is not checked.

All chain references mask the FAT32 high nibble and reject free, reserved, bad,
or out-of-data-region values; EOC is accepted only in its defined range.
Floyd cycle detection plus a fixed 65536-cluster traversal cap bounds work.
Root chains are checked at mount; referenced directory/file chains are checked
when selected during lookup/enumeration; reads revalidate the file chain and
its declared capacity. Premature EOC and sizes larger than chain capacity fail.
Every sector read checks volume bounds and the retained device's registry ID
before calling the generic block API.

Directory scanning is bounded to 1048576 entries per operation and validates
attributes, reserved bits, ASCII 8.3 names, cluster references and sizes. Deleted
entries and volume labels are skipped; malformed dot records fail. Dot entries
never direct pathname traversal. End-of-directory and physical chain end are
both bounded termination conditions. Empty files with cluster zero read as EOF;
nonzero empty-file chains are validated. Reads support arbitrary byte offsets,
sector/cluster crossings, fragmented chains and exact cluster boundaries.

LFN is deliberately unsupported. Every attribute-0x0f entry is ignored without
interpreting ordinals, checksums or UTF-16. Malformed/deleted LFN sequences can
therefore neither create a pathname nor affect a cluster reference; a valid
short alias remains usable. OEM/non-ASCII short names and the special 0x05
first-byte encoding are unsupported. No Unicode naming support is claimed.

## Read-only surface

Open with nonzero flags returns ROFS. Write to a file descriptor returns ROFS.
The existing block write/flush APIs remain UNSUPPORTED. There are no filesystem
write callbacks, FAT updates, writable mounts, create, truncate, rename, unlink,
mkdir, flush/fsync, journal, writeback, NVMe Write or DSM/TRIM additions.

Example normal shell session:

```text
storage
mount nvme0n1p1 /
ls /
ls /system
cat /hello.txt
cat /system/version.txt
stat /hello.txt
checksum /tests/large.bin
cat /initramfs/etc/seyrix-release
umount
```

`checksum` computes FNV1a64 through native open/read/close, reporting byte count.
The fixture generator independently emits SHA256 and FNV1a64 manifests.

## Verification matrix and evidence

Verified on 2026-10-07: all 42 host cases, eight normal FAT32 NVMe shell
configurations, two live NVMe corruption cases, the 16-configuration Phase7A
runtime/storage matrix and all three initramfs regression memory sizes passed.
Each initramfs run completed 20 production filetest/exit cycles. Final normal
kernel ELF and initramfs inspections passed and the normal ISO was restored.
Evidence: `build/phase7b-final-suite.log`,
`build/phase7b-vfs-regressions.log` and
`build/verification/phase7b/results.json`.

Run `tests/Phase7B.ps1` for all focused Phase7A runtime/storage regressions,
FAT32 host tests, normal shell NVMe tests and restoration of the normal image.
`-FullRegression` additionally selects the Phase0–6B.4 chain through Phase7A.
Generated evidence lives under `build/verification/phase7b`; the aggregate
transcript is `build/phase7b-suite.log` when invoked with output redirection.

The host DLL compiles the production block registry, VFS and FAT32 reader;
only the backend disk and execution-context adapter are replaced. Python
independently creates fixtures and compares bytes returned through VFS against
host SHA256. Tests include root/nested files, empty files, sub-sector files,
multi-sector/cluster files, fragmented chains, exact cluster boundaries,
ASCII short aliases, LFN skipping, and directories crossing sector/cluster
boundaries. Both logical sector sizes use one-sector clusters; additional
valid images use two-sector clusters. Active FAT selection is exercised.

The 42 host cases include bad signature/BPB/SPC, FAT16 geometry, overflowing
FAT regions, invalid roots, root loops, truncated devices, bad FAT values,
self cycles and cycles with a prefix, out-of-range clusters, premature EOC,
malformed directory attributes/names, bogus sizes, malformed LFN skipping and
invalid active FAT indices. Tests require zero backend out-of-range I/O and
zero residual VFS handles/device references after each case. Injected backend
read failures also must fail open/read safely. Handle exhaustion, concurrent
handle identity, failed mount/open, unmount refusal, path normalization, seeks,
offsets and EOF are checked.

QEMU boots the ordinary shell with a read-only emulated NVMe namespace holding
GPT plus a FAT32 partition. The normal matrix covers BIOS/UEFI, 512/4096-byte
sectors and MSI-X/forced INTx. It checks inventory, raw-disk mount rejection,
FAT32 mount, root/nested enumeration, actual text contents, metadata, normalized
paths, large-file VFS checksum, preserved initramfs paths and remount. Two
additional NVMe cases exercise root-loop mount failure and premature file EOC.
Their host-generated fixture corruption is applied after the ordinary shell
starts, before mounting. This avoids Limine's own FAT probing of the corrupt
root chain before the kernel is entered. QEMU keeps the namespace read-only;
the only mutation is to the generated host test fixture, with no guest writes.
Every session exits normally and requires the existing exact PMM recovery,
zero file handles/processes and zero user faults.

The `/initramfs/bin/fatfiletest` native probe checks independent process
descriptors, fragmented-file boundary reads, EOF, seek overflow, invalid user
pointers, ROFS on write/open flags, unmount refusal and descriptor exhaustion.
It deliberately exits with 29 FAT32 descriptors open. Parent wait/process reap
must release them before unmount and final shell lifecycle recovery.

Phase7A focused regressions cover StorageHost, NvmeHost and DmaHost plus 16
QEMU combinations: both firmwares, both sector sizes, MSI-X/INTx, one namespace
and dual-controller/multiple-namespace configurations. Existing production
queue/PRP, malformed GPT, interrupt completion, timeout/fatal, DMA quarantine,
device translation and exact PMM/DMA/IRQ/thread accounting assertions remain
in force. Full historical Phase0–6B.4 execution is a separate optional scope;
do not infer that scope from a focused-suite pass.

`tests/VfsRegression.ps1` additionally boots the existing regression kernel at
64/128/256 MiB. It requires the unchanged archive-corruption and handle-pool
assertions plus 20 actual userspace filetest/exit cycles per memory size, with
the existing exact PMM and handle recovery checks. Filetest's four historical
path-rejection assertions were updated to test the newly required separator,
dot and parent normalization; all other file ABI checks are preserved.

## Limitations

One explicit FAT32 root mount, fixed pools and serialized disk operations;
BUSY instead of queuing concurrent filesystem I/O. Linear indexed directory
enumeration and full-chain revalidation favor simplicity over throughput.
Valid chains or directories beyond the fixed budgets fail safely. Only ASCII
8.3 names; LFN content is ignored. Only matching 512/4096 sector formats; no
FAT12/FAT16, exFAT, symlinks, Unix ownership/permissions or writable operations.
There is no physical FAT32 validation claim. Phase7A physical NVMe acceptance
does not constitute Phase7B filesystem acceptance on hardware.
