# Planned memory architecture

Status: planned. Current mappings and stack are supplied by Limine.

First consume and validate the Limine memory map. Reserve kernel, boot metadata,
modules, firmware regions, and current tables/stack; allocate only explicitly
usable RAM. Do not reclaim bootloader memory until dependencies have been copied
or replaced. Implement page-granular physical allocation before a kernel heap.

Plan four-level x86-64 paging initially, 4 KiB pages, supervisor higher-half
kernel mappings, separate user mappings, NX enforcement, and no writable
executable pages by default. Hardware capabilities must be detected before
enabling protections. A physical direct map is an internal kernel facility,
never exposed to users. Own page tables and a guarded kernel stack before
leaving boot mappings behind. Handle TLB invalidation correctly; SMP comes later.

Virtual-memory regions will track ownership, permissions, backing objects and
lifetime. Later add anonymous/file-backed mmap, munmap, mprotect, demand paging,
shared mappings, copy-on-write, and fault-aware user access. Define resource
limits and out-of-memory behavior. These facilities support libc and Wine but
are not implemented by placing compatibility logic in the memory manager.
