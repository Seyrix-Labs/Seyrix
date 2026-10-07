# Read-only NVMe

The driver uses generic PCI enumeration for class `01:08:02`, generic BAR probing
and `pci_map_bar`, and generic interrupt handles. Two controllers and eight active
namespaces per controller are the static limits. Vendor and device IDs are not
used. BAR0's 64-bit pairing and size are validated by the PCI helpers. The NVMe
register/doorbell extent is bounded by BAR size and mapped supervisor-only,
writable, uncached and NX. MSI-X is preferred, then MSI, then routed INTx.
`Build.ps1 -NvmeIrq` restricts the generic allocator for verification only.

The capability parser records MQES, CQR, AMS, TO, DSTRD, NSSRS, CSS and page-size
limits. The driver chooses round-robin, conventional NVM commands, 4 KiB pages
and a power-of-two depth between 2 and 32. Unsupported command sets, page sizes,
queue depths and versions fail closed. Doorbells use the advertised stride.
Ready-transition waits are bounded using `(CAP.TO + 1) * 500ms`, with a secondary
iteration ceiling. Controller transition polling is confined to initialization
and quiesce; command completion does not poll.

Initialization disables CC.EN and confirms RDY clear, allocates zeroed admin
queues, programs AQA/ASQ/ACQ, enables generic IRQ delivery and then CC.EN with
64-byte SQ and 16-byte CQ entries. It confirms RDY, identifies the controller,
requests one queue pair with Set Features, and creates CQ1/SQ1. CQ1 enables
interrupts using device vector index zero, distinct from the LAPIC vector.

Each queue owns depth, tail, head, phase, incrementing CID, status/result and one
outstanding command. A single controller transaction owns the bounce/PRP buffer;
concurrent reads return busy. Publication occurs with IF clear and an SFENCE.
The caller records its thread ID and atomically blocks. The ISR consumes the
completion after its phase check and LFENCE, validates CID/SQID/head, advances the
CQ doorbell and wakes the waiter. Generic dispatch owns the only EOI. The timer
wakes a timed-out waiter; fatal status or invalid completion ownership stops
controller use and requests disable. Command status errors return an I/O error
without pretending data was transferred successfully.

Identify Controller records trimmed/sanitized serial, model, firmware, NN, MDTS,
ONCS and SQES/CQES. NVMe 1.1+ active namespace lists allow sparse namespace IDs;
1.0 uses the bounded sequential NN range. Exceeding the namespace list limit
rejects the controller. Unsupported individual namespaces remain unpublished.
NSZE/NCAP/NUSE, FLBAS and the LBA format are checked. Only 512-byte and 4096-byte
formats without metadata, extended layouts or protection information are exposed.

NVM Read uses a page-aligned contiguous internal bounce buffer, so the caller's
buffer need not be aligned or physically contiguous. Transfers are limited to
128 KiB, further reduced by MDTS. PRP1 addresses page one; PRP2 directly addresses
page two for two-page requests. Larger requests use a separate page of PRP
entries; page count, list capacity, physical overflow and alignment are checked.
No chained PRP lists or scatter/gather user buffers are published to hardware.

Cleanup removes children and namespaces, deletes I/O queues on healthy devices,
clears CC.EN, waits for RDY clear, releases the generic IRQ and disables bus
mastering. DMA is freed only after controller and interrupt quiescence. A failed
reset or IRQ release quarantines DMA and retains the MMIO/context. Static
controller slots and published vectors are not reused during this boot.

Protocol references: [NVM Express specifications](https://nvmexpress.org/specifications/)
and the [Linux ready-timeout implementation](https://code.googlesource.com/linux/torvalds/linux/+/111d0bda8eeb4b54e0c63897b071effbf9fd9251/drivers/nvme/host/core.c).
Physical NVMe acceptance requires a separate hardware boot; QEMU results do not
claim physical-controller validation.


## Temporary physical boot diagnostic

Build A with `./scripts/Build.ps1 -NvmeDiagnostic`, then package with
`./scripts/New-Image.ps1` (ISO) or `./scripts/New-UsbImage.ps1` (UEFI USB image).
Save that image before building B with
`./scripts/Build.ps1 -NvmeDiagnostic -DisableNvme` and the same packaging command.
The B build skips all NVMe PCI discovery, BAR access, IRQ and DMA allocation,
commands, block registration and GPT scanning. These switches default off;
`-Phase7A` remains the existing storage regression mode, not the physical boot mode.

The diagnostic trace goes to framebuffer and serial, identifies the controller
index, and prints BEGIN followed by OK, SKIP, FAIL or TIMEOUT for each major step.
It includes inherited IRQ/bus-master quiesce, both BAR mapping windows, CAP/VS,
EN/RDY transitions, queue allocation/programming, IRQ allocation/enable,
Identify, I/O queue setup, namespace discovery/registration, GPT and completion.
An initialization rejection names the current step; cleanup reports release or
uncertain-DMA quarantine. Normal boot keeps its existing completion and ownership
architecture: RDY waits retain their CAP timeout and fixed polling bound, commands
sleep for IRQ completion with the existing PIT-driven deadline/wakeup. No polling
completion path or new storage functionality is introduced. TTY initialization and the USB-absent screen
clear are suppressed only in this mode so the storage trace survives into the shell;
later console output may scroll earlier checkpoints. Capture the last visible
checkpoint and failure text for each physical A/B boot. Physical results must be
recorded separately from host/QEMU regressions.
