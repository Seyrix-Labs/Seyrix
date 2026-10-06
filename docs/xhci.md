# xHCI implementation

Reference: [Intel xHCI 1.2b specification](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf),
especially controller initialization (4.2), rings/control transfers (4.9–4.11),
registers (5), contexts/TRBs (6) and extended capabilities (7).

The driver is split into `xhci.c` (controller, MMIO, events, requests/ownership),
`xhci_device.c` (root ports, control requests and keyboard endpoint setup) and
`xhci_ring.c` (producer publication and Link/cycle transitions). USB descriptor
and HID report parsing remain separate from host-controller mechanics.

The assigned BAR is mapped supervisor writable/NX/uncached at an owned MMIO
window. BARs over 1MiB, physical misalignment and overlaps with RAM/kernel/
framebuffer regions are rejected. CAPLENGTH, version 1.0–1.2, slot/port/interrupter
counts, AC64, runtime/doorbell alignment/bounds/nonoverlap and context size are
validated. The extended-capability walk is bounded to 256 forward entries;
legacy firmware ownership is acquired with a bounded BIOS-owned wait, then
defined legacy SMI enables are disabled. Supported Protocol capabilities identify
USB2/USB3 ports; nonstandard USB2 PSI speed identities/rates are rejected.
USB3 Gen2/Gen2x2 entries are bounded and ignored so they cannot reject a
controller's supported USB2 companion keyboard. USB3 device enumeration is deferred.

Bring-up waits for CNR clear, stops RS, waits HCHalted, requests HCRST, waits
reset clear and CNR clear, and requires 4096-byte page support. It allocates and
zeros DCBAA, command ring, event ring and a one-entry ERST. Scratchpad pointer
array and buffers are allocated when required (up to 64 buffers). Contexts can
be 32 or 64 bytes. MaxSlotsEn uses the validated controller slot count.

Inherited interrupts and bus mastering are disabled before MMIO bring-up using a
generic PCI quiesce service. `xhci_irq.c` requests an opaque PCI IRQ handle; the PCI layer selects MSI-X, then MSI, then exclusive legacy PIC INTx. Message interrupts use the BSP LAPIC and generic
IRQ ownership; see [the interrupt path](usb-interrupts.md). Bus mastering is enabled
after all referenced pages are initialized and before ERSTBA publication, because
controllers may read ERST during that write even while stopped. CRCR, DCBAAP,
CONFIG, ERSTSZ/ERSTBA/ERDP and interrupter enable are programmed before RS/INTE.
HCHalted must clear before root-port enumeration.
When per-port power control is advertised, ports are powered before checking
connection state, with a bounded settling interval. Connected USB2 ports are
debounced/reset, and PED/CCS plus the speed ID are checked before slot allocation.

All MMIO waits have both tick deadlines and finite iteration ceilings. Requests
use a two-second deadline. No final keyboard or completion polling is used:
command/control completions and interrupt reports arrive through the xHCI ISR.
The bootstrap waits for ISR-produced completion state with IF enabled.

Command/transfer rings occupy one aligned 4KiB page each. 255 producer entries
and one Link TRB use a tracked producer cycle. Parameter/status are published
before control/cycle with an ordering fence. Only one command or EP0 TD is
outstanding; control TDs are padded with Transfer No-ops to keep Setup/Data/
Status together within a segment. Enable Slot, Address Device, Configure Endpoint,
Evaluate Context and Disable Slot are the implemented commands. Completion
matching uses physical TRB address, event type, slot/endpoint and fresh request
state. Late, duplicate and unexpected events cannot satisfy an unrelated request.

The controller produces event TRBs; CPU consumption uses the consumer cycle and
an acquire fence. Each ISR drains at most 64 events, updates ERDP and clears EHB,
acknowledges USBSTS.EINT and IMAN.IP. Port change writes preserve documented
power/wake fields without echoing PED/reset/link-state control bits. Report
processing rearms preallocated buffers only. Controller fatal errors disable
interrupt delivery and DMA; transfer errors stop that keyboard endpoint.

Memory ownership and limits:

| Resource | Owner and lifetime |
| --- | --- |
| MMIO mapping and its page tables | Kernel VMM, permanent uncached/NX window; table pages explicitly counted |
| DCBAA | Controller PMM page; entry zero references scratchpad array |
| Scratchpad array/buffers | Controller PMM pages, published once, resident while controller can reference them |
| Command ring | CPU producer / controller consumer, permanent controller PMM page |
| Event ring | Controller producer / CPU consumer, permanent controller PMM page |
| ERST | CPU initialized before publication, controller reads; permanent PMM page |
| Input contexts | CPU builds before serialized command; retained PMM page per device |
| Output contexts | Controller owns writes, CPU reads only after completion; PMM page per device |
| EP0 ring and descriptor buffer | Serialized transfer ownership; PMM pages per device |
| Interrupt ring/report buffer | One outstanding TD; CPU reads after matching event and rearms; PMM pages per keyboard |
| Device records | Static controller storage, no heap or IRQ allocation |

Normal root-keyboard QEMU initialization owns four controller plus six device
DMA pages (40KiB), with VMM table overhead separately measured. All frame
addresses sent to hardware come from PMM, never from C pointers. HHDM addresses
are CPU aliases of those frames and remain RW/NX. Controller failure frees
frames only after proven stop/reset or before publication; otherwise it disables
bus mastering and quarantines those frames. No retry loop allocates another pool.


Phase6B.2 moves capability parsing, message programming, vector ownership and
MSI-X table mappings into generic PCI services. xHCI retains event-ring draining,
controller acknowledgements and its register-region description. Its BAR uses
`pci_map_bar`. Initialization failure releases the PCI handle after device
quiescing; DMA/frame quarantine behavior remains conservative. No USB protocol,
hub, mouse, storage or broader portability work was added.

