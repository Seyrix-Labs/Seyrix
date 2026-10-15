# Read-only storage architecture

PCI → NVMe, AHCI/SATA or xHCI/USB BOT/SCSI → generic block devices → validated GPT → partition
block devices → read-only VFS/FAT32. The SXR1 initramfs remains the boot root;
the shell can explicitly mount a disk partition. Normal boot discovers all three
backends before starting the interactive shell. The dedicated Phase7A boot reads known fixtures,
checks boundaries/stress, tears down storage and verifies ownership accounting.

`dma_alloc_pages[_below]` allocates 1–256 contiguous PMM pages, page-aligned,
zeroes them before returning and exposes both physical and supervisor/NX HHDM
addresses. The exclusive address ceiling allows DMA32 allocation without
allocating above 4 GiB and then discarding the page. It does not retrofit existing
xHCI allocation policy in this phase. Coherent x86 DMA and one CPU are assumed;
there is no IOMMU or DMA mapping of arbitrary caller pointers.

Each controller owns four queue pages, an Identify page, a PRP-list page and
32 bounce pages: 38 DMA pages. Queues and scratch buffers persist until controller
quiescence; namespace/partition objects use static storage. Live and quarantined
DMA counters distinguish normal ownership from permanently withheld memory.
MMIO mappings retain page-table frames under the existing VMM ownership policy;
`vmm_table_allocations` allows the dedicated test to account exactly for those
frames. Generic PCI retains its config mappings and published vector reservations.

Unsupported: writes, writable filesystems, filesystem/block caches, flush, DSM,
TRIM, UAS, IOMMU, SMP queue scaling, dynamic NVMe/SATA hotplug,
GUI/desktop/mouse, networking and audio. The public block write/flush APIs report
unsupported. No privileged storage API is exposed to userspace.

Phase7B adds an explicit native read-only mount/unmount API and a FAT32 driver
using this block stack. The shell can mount a registered whole device or GPT
partition at `/`; initramfs remains accessible through `/initramfs`.
There are still no userspace raw block writes, filesystem writes or automatic
disk mounts. See [Phase7B engineering report](phase7b-report.md).

Phase7C.1 adds standard PCI AHCI controllers (01:06:01) and directly attached
LBA48 SATA disks, named `sata0`, `sata1`, etc. Each supported port owns a command
list page, received-FIS page, command-table page and 32 bounce pages. Controllers
without 64-bit DMA support allocate all regions below 4 GiB. Reads issue only
READ DMA EXT and sleep for a generic PCI interrupt. Timer deadlines fail stalled
ports; uncertain ownership quarantines every associated DMA region. GPT, VFS
and FAT32 keep the same APIs and implementation. `storage` reports both backend
inventories, and `storage readtest` tests every root block device through
`block_read`. See [Phase7C.1 report](phase7c1-ahci-report.md).

`storage ahci` prints cached AHCI initialization diagnostics for every implemented
port, including absent/rejected ports, link/reset/signature/IDENTIFY evidence and
publication reasons. It performs no MMIO access, rescans, resets or disk commands.
See [the AHCI report](phase7c1-ahci-report.md#physical-port-diagnostics-follow-up).

Phase7C.2 introduced USB Mass Storage BOT/SCSI through existing xHCI. Phase8A
locks it to read-only SCSI/block operations and adds bounded primary MBR
discovery alongside GPT. `usb0`, `usb1`, and their partition children use the
same block/VFS/FAT32 path and shared `storage readtest`. USB disconnect retires
unreferenced trees; mounted trees remain offline until unmount. LUN zero only;
no UAS or media writes. See the [Phase 8A read-only report](phase8a-usb-mass-storage-readonly.md)
and [Phase 7C.2 history](phase7c2-usb-storage-report.md).
