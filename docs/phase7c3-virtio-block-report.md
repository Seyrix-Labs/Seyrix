# Phase 7C.3 — read-only VirtIO Block

## Architecture and supported transport

The new `virtio_block.c` driver publishes `virtio0` through `virtio7` in the existing block registry. GPT children and FAT32/VFS use their unchanged generic paths. `storage` includes cached VirtIO inventory; the existing `storage readtest` automatically includes VirtIO roots without a second implementation.

Transport follows the [OASIS VirtIO 1.2 specification](https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html): modern PCI vendor `1af4`, device `1042`, revision `01`, type-zero header. Modern 1.0/1.1/1.2-compatible common configuration is supported, including longer common structures. Transitional device ID `1001`, legacy I/O transport, VirtIO MMIO, packed queues and notification-data extensions are unsupported. QEMU is configured with `virtio-blk-pci,disable-legacy=on`.

Capability traversal rejects cycles, invalid alignment, absent/duplicate required structures, short/truncated headers, invalid BAR indices, I/O BARs, overlapping required regions, unsupported mapping lengths, and ranges outside BAR bounds. Four mappings cover common, notify, ISR and block configuration. The existing mapper validates physical address width, reserved memory and page arithmetic. Required regions are excluded from MSI-X table/PBA mappings. Notify multiplication uses 64-bit arithmetic and validates the resulting aligned two-byte notification access inside its capability.

Initialization disables inherited interrupt delivery and bus mastering, maps validated capabilities, resets and observes status zero, then advances ACKNOWLEDGE → DRIVER → feature negotiation → FEATURES_OK → queue setup → DRIVER_OK. FEATURES_OK and DRIVER_OK are read back. Failed initialization sets FAILED and performs the same ownership-aware cleanup as shutdown.

## Features and geometry

Only VERSION_1 (required), BLK_SIZE and RO are negotiated. Offered indirect descriptors, EVENT_IDX, geometry, topology, size/segment limits, flush, configurable write cache, discard, write-zeroes, secure erase, zoned and multiqueue features are left unnegotiated. Default direct descriptors and ordinary notifications are used. No offered feature is implicitly accepted. An incompatible device must reject FEATURES_OK; that rejection stops initialization.

Capacity is always in 512-byte sectors. A generation-stable configuration snapshot validates capacity, rejects zero or byte-count overflow, accepts logical block sizes 512 or 4096 and requires capacity divisibility by logical size / 512. Generic block count is capacity / (logical size / 512); each request's sector field is generic LBA × (logical size / 512). BLK_SIZE absent means 512 bytes. RO is recorded in the negotiated feature bitmap, while Seyrix exposes readable=true, writable=false, flushable=false regardless of the backing device's write capability. Optional topology is deliberately not negotiated or reported.

## Queue ownership and ordering

Each device owns 18 DMA pages: one ring, one request/status page and sixteen contiguous bounce pages. Queue zero is a split ring with eight entries. Descriptor table begins at offset 0, available ring at 1024, used ring at 2048; the layout fits one zeroed page. Device maximum must be a power of two in [8, 32768]; configured size is eight. Only descriptors 0 → 1 → 2 are submitted, once per request: 16-byte read header, device-writable bounce data, device-writable one-byte status. Caller pointers never appear in descriptors.

Available/used indices are 16-bit with intentional wraparound. The device writes used entries; the driver owns descriptors until publication, then does not mutate them until a validated completion. Header/data/available entry precede the available index via sfence; mfence precedes the MMIO doorbell. IRQ completion loads used index then lfence before used entry/status and subsequent data copying. This relies on existing coherent x86 DMA mappings and a single-CPU scheduler/IF exclusion convention; it is not an architecture-independent DMA implementation.

Reads validate range and exact byte count, serialize the whole operation, split transfers into at most 64 KiB per queue request and copy from the bounce region to arbitrary aligned or unaligned kernel buffers. All requests are VIRTIO_BLK_T_IN. A successful used length must equal data bytes plus status; malformed delta, wrong descriptor ID, impossible/short length or unknown status fails closed. Status IOERR and UNSUPP become generic errors after validated descriptor retirement.

## Interrupts, timeout and teardown

Existing PCI interrupt allocation prefers MSI-X, with MSI/INTx fallback. The abstraction programs MSI-X table entry zero; configuration and queue vectors both select entry zero and are read back. Other modes select NO_VECTOR. ISR is read-to-clear; shared INTx/MSI completion requires queue ownership indication. MSI-X queue completion may occur without ISR bit zero being set. Unexpected ISR bits, configuration changes and NEEDS_RESET fail the device rather than changing geometry under published handles.

Only IRQ dispatch consumes used entries and completes requests. The waiter sleeps in the scheduler; timer callbacks impose a 500-tick bound. Timeout marks FAILED, wakes the waiter and permanently stops new submissions. It neither rewrites outstanding descriptors nor reuses DMA. Initialization/reset transitions use bounded polling; command completion does not.

Shutdown is deferred while a reader, root or partition reference remains. Otherwise it stops submissions, disables/releases IRQ delivery, resets the device and observes status zero, unregisters children/root and releases DMA. Failed IRQ retirement, reset or unexpected registry retirement quarantines DMA and retains mappings/context. Clearing PCI bus mastering is additional containment and is never treated as proof that DMA ownership ended. Driver slots and quarantined contexts remain resident until reboot. Partial allocations and partial mappings follow the same cleanup path.

PCI hot-unplug/replug is unsupported. Invalid MMIO/interrupt state and timeout fail closed; an absent device cannot prove reset retirement, so resources remain quarantined. No physical VirtIO validation is claimed or required.

## Validation

The executed results and exact matrix are recorded below. Test entrypoints:

- `tests/VirtioHost.ps1`: production driver with deterministic PCI/MMIO/DMA/IRQ device model, 270 lifecycle cases (45 faults × 2 sector sizes × 3 interrupt modes), plus geometry/capability/descriptor/arithmetic checks. Includes feature rejection, bad queue sizes, malformed capabilities, partial mappings/allocations, wrong used ID/length/delta/status, timeout and prohibited reuse, partition translation, wraparound, unaligned/boundary reads, deferred shutdown, reset and interrupt retirement failures. Assert every allocated DMA page is either released or quarantined exactly, with exact IRQ-handle and MMIO-mapping accounting; four additional cases remove each required capability independently, and two reject PCI-header/MMIO-region overlaps.
- `tests/VirtioStorageQemu.ps1`: real QEMU virtqueues and ordinary shell via USB keyboard; readtest, mount, ls, cat, stat, checksum, descriptor regression, umount and session resource recovery. Per-disk QMP write counters must be zero; fixture SHA256 must be unchanged.
- `tests/Phase7C3.ps1`: BIOS/UEFI × 512/4096 × one/two disks × MSI-X/INTx exact teardown (16 boots), followed by 14 ordinary shell cases including mixed NVMe/AHCI/USB/VirtIO. AHCI uses a separate 512-byte fixture because QEMU ide-hd does not expose 4Kn; VirtIO, NVMe and USB use the requested 512/4096-byte fixture. Both hashes are checked. It restores a normal boot image and optionally runs prior regressions.

The `-Phase7C3` build mode runs the shared production readtest and checks exact PMM recovery allowing only measured retained architecture page tables, zero live/quarantined DMA, IRQ baseline, MMIO mapping baseline, two resident threads, no processes/open handles, and an empty block registry after reset.

## Explicit exclusions

No disk write, flush, discard, write-zeroes, erase, zoned write, writable FAT32, installer, SeyrixFS, networking, audio or GUI functionality is introduced. No filesystem or GPT VirtIO special case is added. Concurrency, multiple queues, indirect/event-index/packed-ring optimization, topology reporting, PCI hotplug and legacy transport remain future work.

## Executed results — 2026-10-07

| Validation | Result |
| --- | --- |
| Freestanding C17 build, warnings-as-errors, ELF and initramfs inspection | PASS |
| VirtIO native production transport/queue/read/cleanup model | PASS: 270 lifecycle cases plus four independent missing-capability cases, two capability-overlap cases and helper checks; exact DMA/IRQ/mapping recovery or deliberate quarantine |
| Real VirtIO reset/teardown matrix | PASS: 16 BIOS/UEFI × 512/4096 × one/two disks × MSI-X/INTx boots; exact guest ownership assertions |
| Ordinary shell, real VirtIO queues | PASS: 14 boots; all requested storage/readtest/mount/ls/cat/stat/checksum/umount commands, plus FAT32 descriptor and process-exit checks |
| Mixed NVMe + SATA + USB + two VirtIO disks | PASS: both firmware modes and both VirtIO sector sizes; every root passes the shared readtest, with USB keyboard input |
| QEMU write counters and fixtures | PASS: zero block write operations/bytes in all 30 VirtIO cases; data/SATA fixture hashes unchanged |
| Phase 7A runtime storage regression | PASS: 16 BIOS/UEFI × 512/4096 × one/three namespaces × MSI-X/INTx cases, including exact guest teardown; native block/GPT/NVMe/DMA suites |
| Phase 7B regression | PASS: 42 native FAT32 cases, eight ordinary shell geometry/IRQ/firmware cases, two corruption cases, and VFS syscall/resource regression at 64/128/256 MiB |
| AHCI native regression | PASS: 180 lifecycle, nine cached diagnostic, fifteen link-recovery cases |
| USB native regression | PASS: descriptors/BOT/SCSI, production xHCI bounce/split/partition reads, nested topology, timeout/disconnect/quarantine and partial initialization recovery |
| Focused AHCI ordinary shell regression | PASS: BIOS/UEFI, multiple SATA disks plus NVMe, FAT32 read/failed-mount/remount and zero writes |
| Focused USB storage ordinary shell regression | PASS: BIOS/UEFI, multiple USB disks plus NVMe/SATA, production readtest/FAT32 and zero writes |
| USB keyboard regression | PASS: BIOS/UEFI, USB-only Ring3 shell with MSI-X/INTx, hub hotplug and exact PMM recovery |
| PCI interrupt native regression | PASS: MSI-X page-crossing programming, dual dispatch, function-mask/mapping rollback and vector recovery |

Native and QEMU evidence is under `build/verification/phase7c3/`: `native-results.json`, `results.json`, per-case `*-results.json`, `*-serial.log` and `*-blockstats.json`. Prior Phase 7A/7B evidence is in the existing corresponding verification directories. `Phase7C3.ps1 -SkipPriorRegressions` was used because the Phase 7A/7B and native regressions were executed separately; its `priorRegressions=false` describes that script invocation, not the absence of the separately executed regressions.

This acceptance uses QEMU TCG with real modern VirtIO hardware emulation. KVM acceleration and other hypervisors were not run. No physical VirtIO hardware test or physical acceptance claim is made.
