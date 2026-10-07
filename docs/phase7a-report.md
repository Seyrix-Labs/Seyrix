# Phase 7A — read-only NVMe storage

Status: Phase 7A complete for the emulated target on 2026-10-06. The final native
tests and 16-case guest matrix pass, and regression coverage through Phase6B.4
passes on supported firmware targets. Physical NVMe has not been validated.
The normal interactive kernel/ISO was restored after verification.

## Files in this phase

Added kernel interfaces: block.h, dma.h, gpt.h, nvme.h and memory.h.
Added implementations: drivers/block.c, drivers/gpt.c, drivers/nvme_model.c,
drivers/nvme.c, drivers/storage_test.c and memory/dma.c.
Modified integration: memory/pmm.c and pmm.h (constrained contiguous allocation),
arch/x86_64/paging.c and vmm.h (page-table allocation accounting),
arch/x86_64/pit.c (timeout wakeup), core/main.c (discovery/test boot),
scripts/Build.ps1 (sources and storage test/IRQ options).
Added tests: Phase7A.ps1, StorageHost.ps1, StorageQemu.ps1, NvmeHost.ps1,
DmaHost.ps1, storage_host.c/.py, nvme_host.c, dma_host.c and storage_image.py.
Updated tests/UsbKeyboard.ps1 so shared-INTx topology expects both controllers'
DMA accounting; its per-controller pool and exact PMM checks remain intact.
Added documentation: block.md, nvme.md, gpt.md, storage.md and this report;
updated README.md, architecture.md, roadmap.md and verification.md.
The pre-existing uncommitted Phase6B.3/6B.4 changes were preserved.

## Design and lifecycle

The 64-slot generic block registry owns monotonic IDs, bounded unique names,
read/write/flush capability flags and validated logical geometry. Reads use
nonzero LBA/count requests with an exact buffer length, checked multiplication
and subtraction-based range bounds. Write and flush are unsupported. Partition
devices translate through the parent API and cannot escape their own bounds.

Generic PCI discovers class 01:08:02 devices. The NVMe driver uses generic BAR
mapping and IRQ allocation, preferring MSI-X, then MSI, then routed INTx.
Two controllers and eight active namespaces per controller are supported.
CAP/VS validation checks conventional NVM command-set support, 4 KiB pages,
queue capacity and a bounded register/doorbell extent. CAP's queue/contiguity,
arbitration, timeout, doorbell, subsystem-reset, command-set and page-size fields
are recorded. Only round-robin arbitration and conventional NVM are selected.

Initialization first quiesces inherited firmware IRQs/bus mastering before BAR
probing, then disables EN, waits for RDY clear, programs zeroed admin queues,
enables EN and waits for RDY. Identify Controller records safe fixed-width strings,
NN/MDTS/ONCS/SQES/CQES. Set Features allocates one queue pair; Create CQ/SQ uses
device interrupt index zero. Namespace discovery uses an active namespace list
with sparse IDs where supported and bounded NN enumeration for NVMe 1.0.
Malformed or metadata/protected LBA formats stay unpublished; 512/4096-byte
namespaces become nvmeXnY devices.

Each queue tracks depth, SQ tail, CQ head/phase, CID, outstanding command,
waiter/deadline and completion status/result. One command per queue and one read
transaction per controller bound concurrency. CQ DMA is consumed by the ISR,
which validates completion ownership, updates CQ head and wakes the blocked
thread. The timer wakes timeouts. Generic interrupt dispatch owns EOI. There is
no normal command-completion polling.

Each controller owns 38 contiguous/coherent DMA pages: four queue pages, Identify,
PRP-list and a 32-page bounce buffer. Allocation is constrained by an optional
exclusive physical ceiling, zeroed before use and exposed through supervisor/NX
HHDM mappings. Caller buffers can be unaligned or physically fragmented.
PRP1 handles page one, PRP2 directly handles page two, and larger reads use a
bounded PRP-list page. MDTS and a 128 KiB internal limit bound transfers.

GPT requires protective MBR, both valid headers, reciprocal header locations,
matching GUID/usable ranges, valid primary/backup header and array CRC32, bounded
array locations and matching arrays. It rejects duplicate partition GUIDs,
overlap, out-of-disk/overflow ranges and malformed UTF-16. Up to 16 nonempty
partitions from 16 KiB arrays are decoded before atomic child publication.
Publication failure rolls back newly created children.
Arrays are read one logical block at a time so small backend transfer limits do
not prevent discovery of valid GPT metadata.

Cleanup unregisters children/namespaces, deletes healthy I/O queues, disables EN,
confirms RDY clear, releases the IRQ and disables PCI bus mastering. Only then
can DMA be released. Failed reset or interrupt retirement quarantines DMA and
retains MMIO/context. The native fault harness verifies both ownership outcomes.
Controller failure during boot-time GPT reads also removes published namespace
and partition devices and runs the same quiesce/quarantine cleanup.

## Verification

QEMU matrix (each row passed under MSI-X and forced INTx):

| Firmware | LBA size | Controllers | Active namespaces | Result |
| --- | ---: | ---: | ---: | --- |
| BIOS | 512 | 1 | 1 | Pass |
| BIOS | 512 | 2 | 3 (IDs 1 and 3 on controller 0) | Pass |
| BIOS | 4096 | 1 | 1 | Pass |
| BIOS | 4096 | 2 | 3 | Pass |
| UEFI | 512 | 1 | 1 | Pass |
| UEFI | 512 | 2 | 3 | Pass |
| UEFI | 4096 | 1 | 1 | Pass |
| UEFI | 4096 | 2 | 3 | Pass |

These runs used real emulated NVM Read commands and MSI-X/INTx interrupts, including
single/two/multi-page requests, unaligned caller bounce buffers, both partition
ends and repeated reads. Two controllers retained 76 DMA pages during use;
one retained 38. Confirmed resets released their buffers. Every run asserted the
exact PMM delta including retained page tables: three architecture frames for
MSI-X and two for INTx. DMA live/quarantine, IRQ/file handles, processes and failed
invariants were all zero after teardown; only bootstrap and idle threads remained.
The block registry was empty. For example, BIOS/512/MSI-X measured 0x7a89 PMM
frames before storage and 0x7a86 after, exactly three retained tables. BIOS/512/INTx
finished at 0x7a87, exactly two retained tables. No unaccounted PMM consumption.

Native production-code tests pass for block range/length/overflow checks,
duplicate registration, exhaustion, unsupported writes, child translation,
CAP/page/namespace format validation, PRP alignment/capacity/overflow and GPT
signature/header/array CRC/range/overlap/UTF-16 rejection. Publication collision
tests verify rollback. The production NVMe driver harness tests interrupt-only
sleeping completion, ready timeout, fatal status, malformed Identify, invalid
namespace geometry, bad CID, error status, completion timeout, queue full/wrap,
IRQ allocation/enable/disable/release failure, quiesced release and quarantine
across native MSI-X/MSI/INTx handle modes. Production PMM/DMA tests check physical
contiguity, constrained exhaustion, fragmentation, zeroing/reuse, exact recovery,
under-4-GiB ceilings and idempotent quarantine accounting.
The controller harness executes 21 scenarios under each of three IRQ handle
modes (63 total), including small MDTS limits, already-enabled firmware takeover
and cleanup after transport failure during GPT discovery. The GPT harness uses
a backend restricted to one block per call.

Full Phase0–6B.4 supported regression coverage: PASS. The initial full
`Phase6B4.ps1` invocation completed Phase0–6B.2, then exposed the pre-existing
shared-INTx controller-count assertion in UsbKeyboard.ps1. The guest had two
controllers and exact accounting (104 DMA + 3 page-table + 16 worker pages = 123
PMM pages), but the assertion expected one controller unless DualController was
set. The one-line correction also recognizes IntxShared. Complete Phase6B.3 and
Phase6B.4 runtime suites were then rerun and passed; Phase6B.4 includes all 18
BIOS/UEFI hub, nested keyboard, hotplug and multi-controller sessions plus
negative/native topology tests. Earlier suites retain PS/2, framebuffer/no-COM1,
ACPI/APIC, PCI MSI/MSI-X/INTx, userspace and exact resource recovery checks.
The known UEFI/64 MiB pre-kernel Limine failure remains explicitly UNSUPPORTED,
not a Seyrix pass. Final `Phase7A.ps1 -RuntimeOnly`: PASS, including all native
tests and all 16 guest cases against the completed source. Focused result files
keep their focused scope; regression-summary.json records combined coverage.
Final BIOS/UEFI and 512/4096 matrix: 16 combinations passed.
Forced INTx hardware delivery: passed all eight geometry/topology/firmware cases.
QEMU NVMe exposes MSI-X and an INTx pin, with no conventional MSI capability in
its [PCI initialization](https://qemu.googlesource.com/qemu/+/e5534abeb4575db0afc2664e542b26975413fd5a/hw/nvme/ctrl.c).
Forced conventional MSI on this device is therefore not feasible. MSI handles
are exercised by the native driver harness and the generic PCI regression suite.
Evidence is kept under build/verification and build/verification/phase7a:
regressions-through-6b2.log, routing-regressions.log, hub-regressions.log,
final-verification.log, regression-summary.json, results.json and the sixteen
storage serial logs. Existing earlier-phase evidence remains in its directories.

## Unsupported and scope confirmation

No filesystem writes, AHCI or desktop work were started. No NVMe write command,
writable filesystem, filesystem cache, flush semantics, DSM/TRIM, USB storage,
IOMMU, SMP queue scaling, mouse, GUI, networking or audio was implemented.
Storage hotplug, chained PRP lists, arbitrary DMA mapping, backup-only GPT recovery
and filesystem mounting remain unsupported. No physical NVMe claim is made.
