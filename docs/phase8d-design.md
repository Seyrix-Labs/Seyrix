# Phase 8D memory and process design

The existing PMM, VMM, scheduler, syscall gateway and process table remain the
owners of their established responsibilities. This phase adds bounded anonymous
regions to the existing process-owned frame list. No ABI number or native
syscall changes; these are kernel interfaces for subsequent application work.

## Layout and bounds

Four-level x86-64 paging, one CPU, no PCID/PGE. User addresses are
`[0x00400000,0x80000000)`. Each process has a private PML4 and private lower-half
tables. Upper-half kernel subtrees are shared and supervisor-only. Code remains
RO/X, kernel data and HHDM NX, and CR0.WP remains enabled. Adding a new upper-half
PML4 slot after process creation still requires explicit propagation.

User stacks reserve eight 64 KiB slots starting at `0x70000000`. Each stack uses
one RW/NX page at slot+4096 with unmapped lower/upper guards. Anonymous regions
and the existing ELF loader cannot overlap any part of that reserved arena.
Scheduled kernel stacks remain 64 KiB with guards and deferred scheduler reap;
bootstrap proof and exception stacks retain their documented privileged rules.

The total process frame budget rises from 128 to 1024 pages (4 MiB including
code, data and stacks). There are at most 32 anonymous regions and 12 process
slots. Existing ELF program-header capacity stays 128 independently, preserving
its bounded kernel-stack workspace. These limits are explicit first-milestone
bounds, not support for arbitrary large applications. Each extra owned-list slot
costs 16 static bytes per process; increasing 128 to 1024 costs 172032 bytes across
12 slots, plus region records. There is no dynamic kernel heap.
Clang's target record-layout dump measures `sizeof(struct process)=17520` and
`sizeof(struct user_region)=24`: the process table occupies 210240 static bytes.
The extra region records/counter add 9312 bytes across all slots, for 181344 bytes
of total static growth over the audited process layout. Page-table frames and
scheduler-owned kernel stacks are additional to the 4 MiB user frame budget.

## Region operations and ownership

`process_region_map(p,address,length,writable)` accepts nonzero page-aligned
spans in user bounds, excludes the stack arena, checks available region/frame
slots and every existing leaf before allocation. Pages are fresh PMM frames,
zero-filled in full, exclusively owned by the process, and always NX. No
physical-address, MMIO, shared, executable or alias mapping argument is exposed.
The existing privileged VMM primitives remain kernel-only and require correct
caller ownership; they are not a security boundary against kernel code.

`process_region_unmap` and `process_region_protect` require the exact base and
length of an existing anonymous region. No splitting, partial unmap, fixed-address
replacement, demand paging or POSIX mmap semantics. Both verify all leaves and
owned physical frames before modifying anything. Protect selects RO/NX or RW/NX;
unmap clears leaves, frees frames once, compacts the owned list and region list.
All three operations return bool; false means the operation was rejected or ran
out of memory and left the region/mapping state unchanged.

Allocation failure rolls back every newly installed leaf/frame. VMM privately
constructs missing subtrees before publishing them; unmap prunes empty private
PT/PD/PDPT frames bottom-up. Kernel tables are never pruned by this path. Active
leaf changes invalidate translations with INVLPG before freed frames can be
reused. VMM still owns tables and process code still owns backing frames.

## Synchronization and lifetime

Region mutations save/clear IF and restore the caller's prior interrupt state.
The entire preflight/allocation/publication or teardown runs without scheduling
or blocking. Nested `process_map` IRQ saves preserve IF-clear. This is the existing
single-CPU exclusion model; no SMP, NMI allocator use or TLB-shootdown claim.
Processes with terminated/pending state or outstanding worker I/O references
reject mapping changes. Kernel process pointers are borrowed until reap; callers
must not retain them after the slot is released.

Worker disk operations continue on copied requests in blocked syscall stacks.
`io_references` defers termination, cancellation and now explicitly process reap.
Usercopy may complete for a pending process so the syscall can unwind guards;
the epilogue applies termination after worker references are released. Region
changes cannot race this worker ownership. Ordinary teardown unmaps all owned
pages, closes descriptors, destroys inactive private tables and clears the slot
after thread membership and worker references reach zero. Parent PID/wait logic
is unchanged. Failed user-thread creation retains a tracked stack until reap.
Storage-read and console-benchmark diagnostic worker waits also retain an I/O
reference, so forced cancellation cannot strand their global busy state.
Regression-only checkpoints cancel the real blocked diagnostic caller from its
worker, skip the unrelated diagnostic workload, and assert syscall unwind,
busy-state release, no return to user code and exact frame recovery. Ordinary
builds contain no cancellation checkpoint or fixture caller.
A separate regression-only fixture enters `vfs_io` from a real native syscall
with its request argument on the blocked caller's stack. The worker requests
termination, yields, then reads and updates a sentinel in that argument. The
caller verifies the result after unwind and terminates before returning to user
code. Two repetitions check bridge reuse and exact PMM recovery. This exercises
stack lifetime without needing a disk fault or modifying storage authorization.

## Faults, copies and compatibility

CPL3 unrecoverable faults keep the existing terminate-process path. Page-fault
diagnostics decode present/protection, write/read, user/supervisor, reserved-bit
and instruction-fetch bits along with exact CR2/error/vector. Kernel faults and
NMI/DF/MC retain fatal diagnostics and halt. Real probes assert read-only write,
NX, kernel access, cross-process access and stack guard error codes.

Usercopy now prevalidates the complete page span and permissions before touching
any output byte, then copies through supervisor RAM aliases with IF clear.
Overflow, canonical bounds, U/S and writable copy-out checks remain. A bad later
page fails without prefix mutation. Zero-length direct usercopy still accepts
`[USER_MIN,USER_END]`; file/TTY zero-length operations retain their established
early-success rules. Pending I/O termination is allowed to finish its copy.

Eager allocation is intentional: 1024 pages is a bounded 4 MiB payload, allocation
can fail cleanly at every frame/table boundary, zero-fill happens before user
access, and faults need no allocation or new locks. Demand paging would require
fault-time ownership publication and coordination with workers, region teardown
and allocation failure; that additional state machine is deferred. No GUI,
new executable-loading feature, networking or Phase 8E work is included.
