# Phase 7C.1 — read-only AHCI/SATA

Implementation date: 2026-10-07. Physical acceptance is pending real hardware.

## Production path

Standard PCI class/subclass/programming interface `01:06:01` controllers use
the existing PCI enumerator, UC MMIO mapping, DMA allocator and interrupt
allocator. There is no legacy IDE path. `ahci.c` handles HBA and port ownership;
`ahci_model.c` provides the production capability, IDENTIFY and command builders.
The registry publishes directly attached SATA disks as `sata0`, `sata1`, etc.,
in PCI enumeration/port order. These names are stable for the same boot topology,
not persistent disk identities when hardware topology changes.

The complete path is SATA → AHCI → `block_read` → GPT partition callback →
existing VFS/FAT32. No filesystem code or file ABI changes were needed.
Normal boot initializes NVMe and AHCI before the shell. Cached `storage`
inventory reports both backends and the shared registry. `storage readtest`
uses an ordinary interrupt-enabled worker and tests every root block device:
two independent LBA 0 reads with byte comparison, a two-sector read with
prefix comparison when capacity permits, and the last valid LBA. It prints
production result codes and FNV-1a checksums. The second buffer is unaligned.

## Controller and DMA ownership

The driver disables inherited bus mastering/messages before probing BAR 5.
It rejects I/O, 64-bit, prefetchable, missing, short or misaligned ABARs and
unsupported PCI headers. Capability validation checks AHCI 1.x version,
interface speed, reserved/inconsistent capability fields, nonempty implemented
ports, their count against CAP.NP, and the last implemented register bank against
BAR length. Sparse high port numbers are supported: CAP.NP limits the number
of implemented ports, not their highest index.

BIOS/OS handoff is bounded before HBA reset. One reset removes inherited command
ownership before any driver DMA is allocated; capability/PI consistency is
checked afterward. Interrupt coalescing is disabled when supported. Only
implemented port banks are accessed. Ports stop ST/CR before FRE/FR, allocate
and install their command/FIS tables, request an active link, perform COMRESET,
check the signature, and start FRE before ST. ATAPI, port multipliers and other
signatures are rejected. Empty ports are skipped. Unsupported signatures need
only three setup pages, with no data bounce allocation.

Each supported port owns 35 DMA pages: command list, received FIS, command table,
and a contiguous 128 KiB bounce buffer. The command list is 1024-byte aligned,
FIS area 256-byte aligned and command table 128-byte aligned through the existing
page allocator. S64A-clear controllers allocate every region below 4 GiB.
No caller virtual address is passed to the controller; copying from the bounce
buffer permits unaligned buffers and contiguous virtual buffers whose physical
pages are fragmented. One PRDT entry describes the contiguous bounded transfer,
with a zero-based byte count and no write flag. One command slot per port is
used; NCQ is outside this phase.

IDENTIFY accepts complete ATA devices with DMA, LBA and enabled LBA48 support.
It validates capacity, optional integrity checksum and logical-sector metadata,
and decodes ATA word-swapped model/serial fields. Logical sectors of 512 and
valid 4096 bytes are supported. LBA28-only, malformed, incomplete, unsupported
sector-size and non-ATA devices are rejected. The initial reset diagnostic
task-file status is allowed before IDENTIFY; submitted command status is checked.

Only ATA IDENTIFY DEVICE (`0xec`) and READ DMA EXT (`0x25`) can be built. Reads
are at most 128 KiB; larger requests are rejected as with the existing NVMe
callback. Generic block validation and the driver both check range and exact
length; the command builder independently checks the 48-bit LBA boundary,
count, DMA address overflow, alignment and DMA32 ceiling.

The generic PCI allocator chooses MSI-X/MSI/INTx, using one vector/message.
Port/global W1C interrupt acknowledgement precedes return. A caller sleeps with
the existing IRQ-safe scheduler primitive; only IRQ processing completes a
command after CI clears and task-file, received-FIS and transferred-byte checks.
Timer ticks detect lost controller access/AHCI enable or a five-second command
deadline. Transition polling is bounded separately and yields to the scheduler.
Timeouts and task-file/FIS/link/HBA errors fail the port, wake its waiter, and
retain its DMA. A failed port cannot submit further reads; other ports continue.
There is no command-completion polling or automatic hotplug/recovery path.

Shutdown defers while a reader or filesystem mount owns a device. It prevents
new readers, disables interrupts, proves all implemented command/FIS engines
stopped, disables PCI bus mastering, and removes its own partition/root devices.
DMA is released only after that proof and IRQ release. Failed quiescence or IRQ
release quarantines all associated regions and retains the MMIO/IRQ context.
Cleanup is idempotent. No DMA is freed from interrupt or timeout context.

## Verification

Final result: **PASS** for emulated/native acceptance on 2026-10-07. The final
suite passed 180 AHCI lifecycle cases plus model checks; 22 AHCI ISO guest cases;
and three ordinary raw UEFI guest cases (mixed NVMe/two-SATA GPT/FAT32, empty
SATA, and no SATA disk). All final ordinary shell cases recorded zero whole-boot
disk writes and only IDENTIFY/READ DMA EXT after driver ownership. The preserved
Phase7A matrix passed all 16 guest configurations and storage/NVMe/DMA host
checks; Phase7B passed its 42 host cases, ten FAT32 guest cases and initramfs/VFS
regressions at 64/128/256 MiB. The historical full Phase0–6B.4 chain was not rerun.
Physical SATA acceptance remains pending.

`tests/Phase7C1.ps1` is the reproducible acceptance suite. Its default also runs
the existing Phase7B suite, including Phase7A runtime/storage regressions.
`-SkipPriorRegressions` selects AHCI-only validation.

The native harness includes the production driver and models only hardware and
kernel services. Commands advance only inside `thread_block_locked`; polling
cannot make them complete. It covers 180 lifecycle cases (30 faults/states ×
three IRQ modes × two logical sector sizes), plus model assertions: CAP/version,
short BAR, malformed/absent PI, sparse port 31, ownership handoff, reset, absent
ports, ATAPI signatures, malformed IDENTIFY and checksum, LBA28 rejection,
LBA48 geometry including capacity beyond 32-bit LBA, word-swapped text, 4Kn,
DMA32/64 addresses, PRDT/FIS construction, write-opcode rejection, overflow and
range failures, unaligned maximum-size reads, first/last LBA, partitions,
concurrent/busy/context rejection, IRQ completion, repeated reads, timeout,
task-file/error FIS/short DMA/link failure, lost controller, partial allocation,
mounted-device shutdown deferral, stopped-engine cleanup, failed IRQ release,
quarantine, and idempotent teardown.

The QEMU suite exercises BIOS and UEFI, MSI and forced INTx, one and two SATA
disks, plus simultaneous NVMe/SATA and 512e media. Dedicated fixture boots
exercise 128 KiB reads, partition boundaries and stress, then require zero live
DMA/quarantine/IRQ/block resources and exact PMM recovery after accounting for
retained architecture page tables. Ordinary shell boots mount SATA GPT/FAT32,
run real `ls`, `cat`, `stat`, checksum, native descriptor/EOF/usercopy tests,
unmount/remount, and verify shell lifecycle recovery. Corrupt root/file chains
must fail cleanly. Positive shell tests capture QEMU block statistics and require
zero disk write operations/bytes over the whole boot, plus an
unchanged fixture SHA-256. ATA traces independently require every command after
the driver's ownership HBA reset to be IDENTIFY or READ DMA EXT, covering driver
initialization and GPT scanning as well as shell operations.

QEMU's `ide-hd` model rejects a 4096-byte logical-sector configuration: it requires
512-byte discard granularity, while its block layer also requires that value to
be a multiple of logical sector size. Thus SATA 4Kn is verified in the native
production harness, not claimed as an emulated or physical pass. QEMU SATA tests
use 512-byte logical sectors and 512/4096-byte physical sectors. QEMU also requires
a writable backend for `ide-hd`; tests use disposable generated images with
temporary snapshot overlays and never attach hardware. Initial validation found
that pinned Limine 10.0.0 wrote disk-probe data before kernel entry (512 bytes on
BIOS; 4096 bytes on UEFI). Its UEFI disk indexing calls `WriteBlocks`, even for
unchanged contents. That would violate physical read-only testing. The ordinary
boot dependency is therefore pinned to Limine 10.8.5 commit
`7a9013f305de0bea1f6310e76e7baba30499fef0`, whose disk discovery removes these
write probes. `Fetch-Limine.ps1` upgrades a clean known 10.0.0 checkout or clones
the new pin. There is no installer feature or custom bootloader. Final tests
require zero whole-boot writes, preserve boot counters and ATA traces, and
require only `0xec`/`0x25` after driver ownership. No backing fixture changes.

Single/dual SATA shell fixtures use 128 MiB. Mixed NVMe/two-SATA and raw USB UEFI
boot fixtures use 256 MiB: the 128 MiB mixed fixture ran out of Limine high memory
before kernel entry. The existing Phase7A/7B test memory settings remain intact.

Run results and logs are under `build/verification/phase7c1`,
`phase7c1-validation.log` (prior regressions and initial accounting investigation),
`phase7c1-ahci-validation.log` (intermediate matrix),
`phase7c1-final-validation.log` (final dependency/driver regression matrix), and the existing Phase7A/Phase7B
verification directories.

## Physical test artifact and acceptance

The fresh ordinary image is
`build/verification/phase7c1/physical/seyrix-ordinary-ahci-uefi.img`.
It is a 128 MiB GPT/FAT32 ESP with Limine 10.8.5 x64 removable-media UEFI boot,
ordinary shell/initramfs, both production storage backends, default interrupts,
and no regression, trace, framebuffer probe or diagnostic mode.
Matching kernel/map, SHA-256 hashes and artifact metadata are kept beside it.
The final image SHA-256 is
`4fb84a1bd23b668487acc22f589c8c67c85a6daf3507a036d2e192830218a5dc`.

Boot this image on the machine with the disposable empty 240 GB SATA SSD
connected to a standard AHCI controller, then run:

```
storage
storage ahci
storage readtest
```

Physical acceptance requires the AHCI controller to be detected, the SSD model
and logical geometry identified, `sata0` (or its assigned SATA name) registered,
production LBA reads to return `BLOCK_OK`, repeated LBA 0 bytes to be identical,
and `READ TEST PASS` for that SATA device. Record inventory and read checksums.
An empty SSD may correctly have no GPT partitions; rejected GPT metadata must
not be mistaken for absence. If valid GPT/FAT32 already exists, inventory must
show its partitions and an explicit `mount sata0p1 /`, `ls /`, `cat`, `stat` and
checksum must work, followed by `umount`. Do not create a partition or filesystem
to satisfy this test. An empty SSD need not contain FAT32.

The agent does not write or format the physical SSD. No ATA WRITE, flush/cache
synchronization, TRIM, SMART modification, secure erase, hotplug write handling,
writable FAT32, installer, USB/VirtIO storage or unrelated subsystem is added.
Emulated acceptance does not establish physical acceptance.

## Physical port diagnostics follow-up

Physical testing detected controller 0 as READY but published no SATA device;
`storage readtest` therefore exercised only the existing NVMe disk. Physical
SATA acceptance remains pending. The initial diagnostic follow-up added evidence collection without changing
port discovery. The subsequent recovery policy is described below; storage APIs
remain unchanged.

Run `storage ahci` on the fresh ordinary image. It prints every validated
implemented port, including ports skipped before DMA allocation or IDENTIFY:

- Initial and final initialization snapshots of PxSSTS (decoded DET/IPM),
  PxSIG, PxTFD and PxCMD.
- Initial presence and final active-link detection, whether COMRESET was
  attempted and whether it established DET=3/IPM=1.
- ATA, ATAPI, enclosure, port-multiplier or unknown signature classification.
- Whether IDENTIFY was actually submitted, its completion result, saved IRQ
  status, task-file status, received-FIS status/error and DMA byte count.
- Successfully parsed model, capacity in logical sectors and logical sector size.
- The initialization stage/reason for skipping, rejecting or publishing the port.

Snapshots are taken during initialization before rejected-port cleanup and
before GPT reads. They are frozen thereafter: the command does not read MMIO or
DMA, issue ATA commands, reset, rescan or allocate a worker. The existing storage
information syscall uses selector 2 for this report. A failed controller whose
register layout never validated cannot safely enumerate port registers; the
report explicitly states that limitation.

A DET=0 port is skipped cheaply only when there is no credible pre-reset
DET=3 evidence. DET=4 and other unsupported states remain skipped. The report
records the post-reset SSTS separately and shows whether pre-reset presence
justified recovery.
COMRESET success means an active link was established; subsequent task-file or
IDENTIFY failure is reported separately. READY describes controller readiness,
not the presence of a successfully published SATA disk.

Native regression checks assert zero MMIO reads/writes and command issues from
reporting, including after controller cleanup. The 180 existing lifecycle cases
and model checks are preserved; nine additional initialization cases validate
IDENTIFY task-file/FIS/HBA errors, short transfer, link loss, COMRESET failure,
post-reset BSY/DRQ timeout, offline PHY and unsupported DET diagnostics. QEMU shell cases invoke the
command twice and compare read/write/flush accounting before and after it.
Follow-up validation passed: 180 lifecycle cases plus model checks and nine
physical diagnostic failure cases; 22 BIOS/UEFI MSI/INTx AHCI ISO cases and three
raw UEFI artifact cases. Whole-boot disk writes remained zero and repeated
cached reports did not change disk I/O counters. The full historical Phase7A/7B
suite was not rerun for this reporting-only follow-up; its existing coverage and
implementation were preserved. No NVMe or generic block/VFS investigation was
performed.

Validation logs: `ahci-physical-diagnostics-validation.log` and
`ahci-physical-diagnostics-host.log`.

## Physical HBA-reset link-loss recovery

Physical diagnostics showed implemented ports 2 and 4 with initial
PxSSTS=0x133 (DET=3/IPM=1), ATA signature 0x101 and PxTFD=0x50, followed by
post-reset DET=0. The previous policy skipped those ports before COMRESET.
AHCI discovery now preserves the pre-reset evidence and treats initial DET=3
followed by post-reset DET=0 as a justified recovery candidate. Invalid/all-ones
MMIO is never treated as an empty recoverable link. This changes only AHCI port
bring-up; NVMe, generic block, GPT, VFS and filesystem code are unchanged.

Recovery uses the existing stopped-port/FIS DMA setup and bounded COMRESET.
PxCMD.ST remains clear during PxSCTL.DET transitions. The posted DET=1 assertion
is read back, then held across two fixed ~100 Hz timer boundaries, guaranteeing
at least one complete delivered timer period even when the first boundary is
immediate. This exceeds AHCI's minimum 1 ms assertion requirement. An iteration
bound also rejects a timer that stops advancing. After DET=0 is restored,
software waits at most 500 delivered ticks (~5 seconds) for DET=3/IPM=1; only
then does it wait for task-file BSY/DRQ to clear, classify the refreshed signature
and submit IDENTIFY. Task-file readiness has its own 500-tick bound. Failed
recovery retains DMA until existing cleanup proves quiescence or quarantines it.
No completion polling or ATA writes are introduced.

Truly empty DET=0 ports before and after HBA reset incur no COMRESET wait,
allocation or IDENTIFY. A recovered ATAPI, port-multiplier, enclosure or unknown
signature is still rejected. Already visible DET=1/3 ports keep their existing
bring-up path. No automatic runtime reset/rescan or hotplug behavior is added.

`storage ahci` still reads cached state only. It now displays initial registers,
post-reset SSTS with DET/IPM, explicit lost-link/recovery flags, final registers,
COMRESET result and IDENTIFY/publication evidence. To retest physically, boot the
fresh ordinary UEFI image and run `storage ahci`, `storage`, then
`storage readtest`. A successfully recovered disk should show initial DET=3,
post-reset DET=0, recovery YES, COMRESET SUCCEEDED, final DET=3/IPM=1, ATA
signature, IDENTIFY completion OK, geometry and SATA block publication.
Physical acceptance is pending another boot; no physical disk was accessed by
the agent.

Native coverage adds all five requested scenarios under MSI-X/MSI/INTx (15
cases): restored/published link, failed bounded recovery, truly empty port,
unsupported recovered signature, and three implemented ports consisting of one
recovery candidate, one unaffected active disk and one empty port. Tests verify
reset assertion duration, command/DMA counts, port isolation, cached diagnostics
and clean resource recovery. Existing 180 lifecycle cases and nine diagnostic
failure cases remain intact. The complete Phase7C1 gate passed, including
Phase7A NVMe regressions, Phase7B native/FAT32/VFS regressions, all 22 AHCI ISO
cases and all three raw ordinary UEFI artifact cases. Disk-write accounting
remained zero and cached reports issued no disk I/O. Validation logs:
`ahci-link-recovery-validation.log` and `ahci-link-recovery-host.log`.
The fresh image hash above and adjacent SHA256SUMS/artifacts.json identify this
recovery build; physical acceptance remains pending.

## References

Register layouts, ownership transitions and DMA structures follow the
[Intel AHCI 1.3.1 specification](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/serial-ata-ahci-spec-rev1-3-1.pdf).
The initial diagnostic status was cross-checked against the
[QEMU AHCI device implementation](https://github.com/qemu/qemu/blob/master/hw/ide/ahci.c).
The boot dependency correction follows the disk discovery implementations in
[Limine 10.0.0](https://github.com/limine-bootloader/limine/blob/v10.0.0/common/drivers/disk.s2.c)
and [Limine 10.8.5](https://github.com/limine-bootloader/limine/blob/v10.8.5/common/drivers/disk.s2.c).
