# Memory subsystem

`pmm.c`: usable-only 4 KiB frame allocator, metadata reservations and self-tests.
`vmm_test.c`: mapping/query/unmap/permissions and guard checks.
Hardware tables live in `../arch/x86_64/paging.c`; contracts in
`../include/seyrix/pmm.h` and `vmm.h`. See `docs/memory.md` for ownership.
Single CPU, disabled maskable interrupts; no heap or user address spaces.
