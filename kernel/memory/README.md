# Memory subsystem

`pmm.c`: usable-only 4 KiB frame allocator, metadata reservations and self-tests.
`vmm_test.c`: mapping/query/unmap/permissions and guard checks.
Hardware tables live in `../arch/x86_64/paging.c`; contracts in
`../include/seyrix/pmm.h` and `vmm.h`. See `docs/memory.md` for ownership.
Single CPU, disabled maskable interrupts; no heap. Private process address spaces
use the existing VMM and process ownership list. Phase8D adds eager anonymous
regions, private empty-table reclamation and full-span usercopy validation; see
`docs/phase8d-design.md` and `tests/Phase8D.ps1`.
