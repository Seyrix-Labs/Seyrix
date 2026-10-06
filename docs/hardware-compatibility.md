# Hardware compatibility procedure

Phase6B is under development. A successful ACPI discovery message is not evidence
of working IOAPIC, ECAM, USB hubs or physical keyboard input.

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

No new physical results are available in this development session. The AMD B550
machine mentioned in prior reports is one pending validation target. Additional
Intel/AMD systems with different firmware/topology remain pending.
