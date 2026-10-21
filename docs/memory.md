# Phase 1 memory architecture

Limine base revision 3 supplies initial mappings and stack. Seyrix requests memory
map, HHDM, kernel address and explicitly four-level paging responses. Validation
rejects missing responses, unsupported revisions, invalid counts/null entries,
empty/overflowing ranges, unknown types, overlaps and invalid addresses/modes.
The kernel must fit in a kernel/modules reservation. Response objects, pointer
arrays and entries must fit in bootloader-reclaimable memory. The validated map
is copied into kernel-owned storage. There is an explicit 512-entry limit; excess
entries fail loudly. Limine is trusted to provide accessible pointers; these
checks do not turn a corrupted loader into a security boundary.

The PMM uses eligibility and allocation bitmaps indexed by physical frame number.
Only complete 4 KiB pages inside usable regions are eligible. Gaps, frame zero,
kernel/modules, framebuffer, firmware, ACPI, bad memory and all loader memory
remain reserved. Both bitmaps occupy a contiguous usable extent permanently
removed from eligibility. Their size scales with the highest usable frame;
extremely sparse maps need substantial metadata. Failure to find sufficiently
large contiguous metadata storage panics. Frames themselves need not be contiguous.

`pmm_alloc_page()` returns a physical address or zero on OOM. `pmm_free_page()`
returns false for unaligned, out-of-range, noneligible or double frees. Allocated
pages are not implicitly cleared. No heap or bootloader reclamation exists.
No framebuffer/module request is needed to protect their memory-map reservations.
Actual modules were not loaded during verification.

Architecture paging code inspects inherited CR3 and kernel/stack mappings,
including huge leaves when walking Limine tables. It builds a separate PML4 and
all subordinate tables from PMM frames. Owned tables use 4 KiB supervisor leaves.
Kernel text is RX, rodata R+NX, writable sections and stacks RW+NX. The HHDM maps
usable/kernel/loader/ACPI RAM with NX; kernel text/rodata aliases and ACPI are
read-only. Reserved MMIO, framebuffer and bad memory are not direct mapped.
NX capability is required; EFER.NXE and CR0.WP are enabled. Clearing inherited
CR4.PGE flushes global translations before the CR3 switch.

`vmm_map_page()` refuses unaligned/noncanonical addresses, out-of-format physical
addresses, replacement and W+X. Missing subtrees are built before publishing;
uncommitted frames are returned on OOM. `vmm_query_page()` returns the physical
byte address and effective write/execute flags. `vmm_unmap_page()` removes one
leaf, invalidates its local TLB entry and leaves the backing frame owned by its
caller. Empty tables are retained for reuse. VMM-owned table frames must never
be freed by callers. These are privileged primitives; the process layer adds
bounded private user-region ownership for native applications.

Native process mappings are limited to 1,536 owned pages and 32 regions per
process. Syscall 25's `SEYRIX_MEMORY_ALLOC` maps a reclaimable, writable,
non-executable region in the low user arena; `SEYRIX_MEMORY_FREE` takes its
exact base and releases its pages. Allocations use the virtual range
`0x10000000`–`0x60000000`, are page-rounded and limited by
the remaining per-process page budget. The API does not expose physical
addresses, another process's mappings, or shared mappings. Process teardown
reclaims all remaining owned pages. `process_region_map` remains the
explicit-address kernel interface, while user allocation/free uses the
dedicated reclaimable path.

The kernel stack has 64 KiB above a 4 KiB unmapped guard at
`0xffffffff90000000`; top is `0xffffffff90011000`. Separate 64 KiB guarded IST
stacks have guards at `0xffffffff90020000` (double fault),
`0xffffffff90040000` (NMI) and `0xffffffff90060000` (machine check).
TSS initialization uses static emergency stacks until paging is ready, then sets
ISTs and RSP0 to the owned stacks. An Assembly continuation switches stacks
without returning to the loader stack. A guard catches sequential overflow;
arbitrary jumps beyond a guard and bad kernel pointers remain possible.

Operations require one CPU and disabled maskable interrupts. Region ownership
and free are currently single-vCPU operations; no SMP allocator synchronization
or empty page-table reclamation is implemented. SMP/IRQ allocation will require
locks, per-CPU TSS/stacks and TLB shootdowns. Bootloader memory stays reserved,
including the old stack/tables. Initial tables consume approximately one page
per 2 MiB of direct-mapped RAM plus upper-level tables. Future work includes
safe loader reclamation and synchronization, and later separate user address
spaces.
