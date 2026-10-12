# Phase 8B filesystem design

Date: 2026-10-11. This document defines the v2 format before implementation.

## Scope and compatibility

SXFS v2 reuses the existing request API, VFS adapter, I/O worker, native ABI,
exclusive block owner and power barrier. The isolated `-Phase8B` build inherits
the Phase8A protection gate and additionally selects v2. Ordinary builds exclude
both cores. Phase8A remains a separately buildable v1 regression. V2 explicitly
rejects v1; there is no automatic migration or formatting.

The only v2 grant is modern VirtIO, PCI 0000:00:06.0, exact zero-padded GET_ID
`SEYRIX-SXFS-8B`, exactly 32768 sectors of 512 bytes (16 MiB). Physical drivers,
alternate identities, overlapping claims and geometry changes remain denied.

## Disk layout

All integers are little-endian; C structs are never written to disk. There are
512 inode slots, including root, and a 1 MiB maximum regular file size.
Each bank contains one 512-byte header and 448 metadata sectors. Bank headers
are at sectors 0 and 449; data sectors start at 898.

Header fields: magic `SXFS8B02` at 0, version 2 (u32) at 8, metadata FNV-1a-32
at 12, nonzero generation (u64) at 16, header checksum (u32, zero during hashing)
at 24, sector count (u32) at 28, node count (u32) at 32, payload bytes (u32) at
36. Bytes 40..511 are zero. Odd generations belong to bank 0, even generations
to bank 1; the initial identical generation-1 banks are the sole exception.

Metadata: 512 64-byte inode records (32768 bytes), 32768 u16 allocation links
(65536 bytes), then 32768 u32 data checksums (131072 bytes). Total: 229376 bytes.
Inode: type at 0 (0 free, 1 file, 2 directory), zero at 1, parent u16 at 2,
zero-padded name[32] at 4, size u32 at 36, first sector u16 at 40, allocated
sector count u16 at 42, zero reserved bytes 44..63. Root contains only type 2.
Names retain v1 restrictions. Parents must be live directories; bounded ancestry
rejects cycles and duplicate sibling names. Free records are entirely zero.

Allocation links are 0 for free, 65535 for end, 65534 for reserved metadata,
or a data-sector index. A file owns exactly ceil(size/512) sectors; an empty file
has zero first/count. Directory size/first/count are zero. Reserved sectors have
zero data checksums; free sectors also have zero checksums. Validation reconstructs
ownership in a bounded bitmap, rejects duplicate ownership, orphan allocation,
cycles, invalid lengths and out-of-range links. Mount also checks every allocated
sector checksum and requires zeros past EOF. Checksums detect accidental damage,
not malicious substitution or cryptographic collisions.

## Transactions and recovery

Metadata uses two snapshots; data uses sector-level copy-on-write. Preflight
reserves replacement sectors using the union of active and candidate allocation,
so no active sector is overwritten. Unchanged sectors may be shared between
successive snapshots, but never between two files in one snapshot. Changed and
extended sectors are written to new sectors; sparse extension is zero-filled.
Shrink clears the retained final sector through copy-on-write. Delete and shrink
reclaim sectors for later transactions. COW needs temporary headroom; disk-full
may occur before every data sector is occupied.

Commit order: invalidate inactive header and flush; write replacement data and
candidate metadata; flush; write checksummed generation header; flush; publish
in memory. Preflight failures do no writes. Any read I/O or uncertain write/flush
poisons the session; no automatic retry follows. A poisoned kernel session retains
its exclusive claim until reboot. A fresh mount validates each bank independently
and selects the newest complete valid bank, falling back to the other bank when
one is incomplete or corrupt. Two valid banks must be consecutive generations,
or identical initial banks. Two invalid banks fail closed. Mount never repairs
or writes. Corrupt newer data can therefore recover the older valid snapshot.

Fixed volume storage comprises two metadata buffers, two 4 KiB bitmaps and
512-byte scratch buffers, under 470 KiB regardless of data occupancy. No recursion,
disk-sized RAM allocation or disk-controlled unbounded traversal is used. Native
writes retain a bounded copied input; multiple calls may build larger files.
There is no POSIX layer, rename, permissions, general physical write grant or SMP
claim. Fault injection and QEMU reboot establish only their tested fault models,
not arbitrary host or physical power-loss safety.
