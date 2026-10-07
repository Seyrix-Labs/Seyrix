# Hardware compatibility procedure

Phase 6A physical boot, USB keyboard and xHCI message interrupts were validated by
the project owner. Phase 6B.4 adds generic bounded hubs and keyboard hotplug; its
QEMU results do not substitute for new physical topology validation.

Use the same image on each machine. Record its SHA-256, build options and source
state, then capture serial output when available and framebuffer diagnostics.
Use vendor/model names only to identify the test system, never to select code.

For every machine record:

| Field | Measurement |
| --- | --- |
| Motherboard/system model, CPU, firmware version | |
| BIOS or UEFI, image SHA-256 | |
| ACPI root type, validation outcome | |
| PCI configuration method and segment ranges | |
| APIC mode, BSP destination, discovered IOAPICs | |
| xHCI segment:bus:device.function and diagnostic VID:DID | |
| BAR type/address, MSI-X/MSI/INTx capability | |
| Chosen interrupt mechanism and vector | |
| Root-port protocol and keyboard topology | |
| Keyboard VID:PID and interface | |
| `help`, `echo usb works`, `hello`, Backspace/Enter results | |
| ISR/report/drop/error counts and PMM recovery | |

For USB validation disable PS/2 input in the test configuration where feasible.
Exercise a root USB2 connection, USB2 keyboard on a USB3 receptacle, composite
keyboard, external hub, two keyboards and each xHCI controller. Repeat with
PS/2 alone, both backends and no supported keyboard. Boot must remain bounded.
Physically swapping the same keyboard between ports is useful evidence; changing
an emulated PCI vendor ID is not a capability-combination test.

Classify failures by the earliest missing milestone: ACPI, PCI configuration,
LAPIC, IOAPIC, MSI/MSI-X, xHCI, USB enumeration, hub, HID, TTY. Preserve logs before
changing code. Investigate standards-compliant behavior first. A quirk requires
documented evidence, an isolated mechanism and its own regression coverage.

No new physical results are available in this development session. The previously validated AMD B550
machine is a regression target for the new hub/hotplug image. Additional
Intel/AMD systems with different firmware/topology remain pending.

For Phase 6B.4 capture capability revision, CAPLENGTH/context size, HCSPARAMS1/2/3,
HCCPARAMS1/2, protocol owner/range, PSIV and decoded USB speed. Record root physical
port, route string, depth, keyboard VID:PID and selected interface. Test direct,
one hub, nested hub, unplug/replug during pending interrupt IN, two keyboards,
and each controller. High-speed hub plus low/full-speed keyboard is necessary to
validate TT scheduling physically. Multi-TT hubs currently use single-TT alternate
zero. Use a correctly sized descriptor for eight-port hubs. No motherboard-specific
quirks are enabled. USB mouse remains deferred until desktop/windowing.
