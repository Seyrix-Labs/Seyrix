# Phase 8H baseline coverage and missing acceptance evidence

This inventory examines existing runners and assertions. It is not a substitute
security scan. A listed case means a test exists; execution results belong to
the preparation evidence summarized in [the current engineering report](latest-2026-10-20-phase8b5.md).
Items marked missing below are missing from this selected baseline or require
additional case mapping; they are not confirmed kernel defects.

## Selected existing baseline

`tests/Phase8H.ps1 -QemuBaseline` creates a fresh source copy and runs nine host
entry points, then the unchanged full `Phase8G.ps1 -Qemu` runner. Generated test
files and Python caches remain inside that source copy; outer logs and manifests
remain in its parent evidence directory. The outer summary always retains
`phase8hStatus: PENDING` and `deepSecurityScan: BLOCKED`.

| Area | Existing coverage selected | What it does not establish |
|---|---|---|
| ACPI, PCI and routing | `Acpi.ps1`, `Pci.ps1`, `Routing.ps1`: production parsers/models with synthetic tables and config space | Every firmware variation or physical interrupt route |
| DMA, storage, GPT | `DmaHost.ps1`, `StorageHost.ps1`: ownership, bounds, geometry, parsing and block contracts | Real controller DMA isolation or physical durability |
| AHCI, NVMe, VirtIO | `AhciHost.ps1`, `NvmeHost.ps1`, `VirtioHost.ps1`: modeled transport/completion/failure/retirement contracts | Host cases alone do not establish guest storage acceptance; see supplemental selection |
| Serial startup | `SerialBootHost.ps1`: absent, delayed, frozen and disappearing UART conditions | Current physical boot sequence reliability |
| IPC host | Five exported groups: ownership, FIFO/framing, blocking predicates, bounded limits/token exhaustion, explicit spawn transfer | Exhaustive interleavings of all process/I/O/device lifetimes |
| Native IPC | 64/128/256 MiB; three server sessions, foreign-handle rejection, blocking, peer faults, orphan teardown and recovery | SMP, long-duration mixed-load soak, physical IPC |
| IPC lifecycle | Regression image at 64/128/256 MiB: eight real Ring 3 waiters, wake-all, forced cancellation and deferred I/O | A complete schedule-space proof |
| ELF/startup | Existing host mutations exercise image and VFS loader paths, short/error reads, overlap, unsupported features, permissions and allocation budgets; native matrix at 64/128/256 MiB | Per-allocation-site fault injection throughout every spawn path; writable-file snapshot consistency |
| Memory/process/usercopy | Phase 8D matrix checks zero-fill, guards, RO/NX faults, span overflow/canonical bounds, bad-tail atomicity, real exhaustion, table rollback, blocked worker cancellation and exact PMM recovery | Every PMM misuse path, every return-frame state, or a complete syscall-by-syscall boundary matrix |
| Graphics/HID | Phase 8F host groups and native matrix: ownership, clipping/RGB, events, buttons, held-button unplug/replug, fault/cancel/reuse and terminal pixel checks; ordinary 128 MiB fixture refusal | Display scanout latency, compositor behavior, arbitrary HID devices |
| Wake/clock | `Phase8FOptimizationHost.ps1`: production scheduler and diagnostic clock contracts | Fresh before/after performance comparison |
| FAT32 | Host fixture geometries include 512/4096-byte sectors, fragmentation, malformed chains, directory boundaries, read failures, 64-handle exhaustion and detach recovery | Complete disk/controller guest coverage in this run |
| SXFS v3 | Core host: deterministic 64 MiB bytes/remount, 4096 objects, sixteen levels, sparse boundaries, write/flush failure cuts, corruption and exhaustion; VFS host: ownership, aliases, stale vnodes and poisoned operations | Host cases alone do not establish separate-QEMU persistence or live interruption; see supplemental selection |
| Power and physical gates | PowerSyncHost mocks; PhysicalOwnershipFence rejects before compilation/I/O; PhysicalBlockHost uses callback counters only | Physical power control, physical I/O, or authorization to write any device |
| USB | INTx, MSI, MSI-X; both-capability hub/hotplug; USB topology/HID/storage host tests via Phase 8F | Every controller, interrupt-storm fault, removal timing or unsupported topology |
| Production packaging | Final ordinary build, ELF/initramfs inspection, existing fixture/writer symbol rejection, SHA256 artifacts | Byte-for-byte reproducibility or a complete source-to-binary privilege inventory |

The Phase 8G runner invokes Phase 8F, 8E and 8D with `-SkipRegression`, then
explicitly runs its other host/USB checks. Its `fullRegressionExecuted: true`
means that configured chain, not all historical suites. Phase 8D's regression
image runs boot self-tests, but dedicated Phase 1/2 fault-image loops are not
all repeated by this selection.

## Supplemental existing storage selection

`tests/Phase8H.ps1 -StorageBaseline` uses another fresh source copy and skips
the already completed host/Phase 8G chain. It selects the unchanged runners
below. Invocation is not a result; completed outcomes and evidence belong in
the stress report.

| Existing runner | Selected configuration and assertions | Limit |
|---|---|---|
| `StorageQemu.ps1` | 128 MiB; 512-byte single namespace, then 4096-byte dual controller/three namespaces; MSI-X, GPT/PRP/partition assertions, released resources, zero invariant failures, unchanged fixture hash | BIOS only; no current NVMe INTx or UEFI run |
| `AhciStorageQemu.ps1 -MultipleDisks` | 128 MiB; two 512-byte disks, MSI, GPT/bounce/partition assertions, DMA/IRQ/PMM cleanup; QEMU snapshot overlays | No physical AHCI, INTx or power-loss claim |
| `Phase8CQemu.ps1` | 256 MiB; separate writer/reader guests, 64 MiB deterministic data, 4096 objects, depth 16; eleven identity/geometry/corruption/recovery cases; protected virtual-disk hashes | VirtIO disposable files only; no physical durability claim |
| `Phase8CLiveQemu.ps1` | 256 MiB; existing baseline plus three commit-interruption stages, terminating the test's own QEMU and recovering in a new process | Selected commit checkpoints, not arbitrary power-cut coverage |
| Ordinary build and `Phase8CQemu.ps1 -Production` | Restored ordinary ELF/initramfs inspections and existing fixture/writer symbol rejection; forbidden writes leave all virtual image hashes unchanged | Complete binary privilege inventory remains pending |

Every disk path is generated beneath the isolated copy. The tests use regular
files, with no raw-device path or host-device passthrough. Virtual protected
devices are regular test files too. The runner archives each build variant
before subsequent builds replace files inside the copy. Existing 512 MiB
`UsbStorageQemu`, `VirtioStorageQemu` and `WritableStorageQemu` configurations
are not selected; the requested 64/128/256 MiB scope is not expanded.

## Resource assertions already present

`phase8g_qemu.py` checks equal initial/final PMM counts, zero final endpoint,
handle, message, waiter, process and VFS-open slots, four final service-thread
slots, equal created/terminated/reaped process counts, and zero invariant failures.
It requires 146 process lifecycles, 84 completed waits, four contained faults,
15,480 sends and 15,456 receives per RAM profile. The difference is intentional
receiver-close discard, not an inferred message leak.

`phase8f_qemu.py` independently checks PMM equality, 13 completed process
lifecycles, 12 waits, one contained fault, zero process/open slots, four final
service-thread slots and no invariant failures. Phase 8D requires real PMM
exhaustion, rollback and worker cancellation markers plus frame-count equality.
These scripts assert particular workloads, not unrestricted lifetime correctness.

## Acceptance cases still to map or execute

1. **Blocked scan:** all production-code security review and finding validation
   remain blocked. No baseline PASS can satisfy that gate.
2. **CPU entry/return:** map current regression markers to SYSRET fallback,
   noncanonical RIP/RSP, RFLAGS, SWAPGS windows, stack alignment and nested
   exception containment. Re-run dedicated fault images after review. Existing
   scheduler sentinels and ordinary boot do not cover every return state.
3. **Complete ABI matrix:** map all 25 syscall numbers (0–24, graphics at 22)
   to invalid pointers, zero/maximum/overflow lengths, error convention,
   caller capability and cancellation behavior. Existing tests are organized
   by phase, not a complete dispatch-entry acceptance ledger.
4. **Initramfs parser:** packaging inspection checks generated archive records
   and ELF contents. A dedicated malformed archive corpus against the production
   mount/parser was not located in the selected host runners. Establish exact
   current boot-fixture coverage before adding cases.
5. **Allocation failure coverage:** enumerate allocation/publication sites and
   link each to a rollback case. A few ELF budgets plus PMM exhaustion do not
   demonstrate every partial-startup failure path.
6. **Mixed lifecycle stress:** IPC, graphics event wake, deferred VFS I/O,
   process fault/cancel and USB removal each have tests. Add only justified,
   bounded combinations after review, with deterministic seeds and exact
   process/thread/frame/handle/endpoint/DMA baselines.
7. **QEMU storage:** the supplemental selection above covers selected existing
   NVMe, AHCI and SXFS guest cases, subject to its recorded outcomes. USB and
   standalone VirtIO storage guest matrices, other interrupt modes, and storage
   coverage across every requested RAM profile remain outside this selection.
   Do not count host mocks as guest read/write or crash-recovery verification.
8. **Boot/shutdown and endurance:** a dedicated repeated boot/shutdown campaign
   and a bounded long-duration workload remain unexecuted. Current tests boot
   several guests and check orderly shutdown for functional cases; that is not
   an endurance campaign.
9. **Performance:** preserve comparable workloads and repeated samples for IPC,
   scheduler wake, usercopy, presentation, queue age, drops and masked time.
   Existing test wall time is not kernel timing. Physical display latency stays
   outside QEMU acceptance.
10. **Build reliability:** fresh double-build comparison, prerequisite failure
    controls, complete test-only symbol/manifest inventory, and dependency hashes
    beyond top-level executables remain to be assessed. Executable hashes do not
    hash every DLL loaded by the host tools.

No additional hardware profile is accepted by this preparation. BIOS q35/TCG,
one vCPU and 64/128/256 MiB are the selected guest scope. UEFI, physical devices,
SMP, generic HID, dynamic linking and Phase 9A remain outside this run.
