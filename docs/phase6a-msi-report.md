# Phase 6A physical USB interrupt fix — 2026-10-06

Implemented MSI-X -> MSI -> exclusive legacy PIC INTx. The previously observed
physical stop after xHCI reset/readiness was a routing failure, before enumeration.
No AMD IDs or per-device vectors were introduced. BSP vectors are allocated from
0x50..0x6f and use generic ownership/dispatch plus LAPIC EOI. PIC/PIT/PS2 remain.
See [implementation and diagnostic mode](usb-interrupts.md).

**Physical USB keyboard typing remains unverified; Phase 6A is not complete.**
Physical MSI/MSI-X selection, vector and ISR count require the next target boot.
Expected end milestone is `USB PHASE: key delivered to TTY`; milestones also
identify run, root connection, descriptor, HID interface, endpoint, first ISR,
first transfer and first report. Capture the entire framebuffer output from both
controllers, then type `help`, `echo usb works` and `hello`, testing Backspace/Enter.

## Measured results

| Gate | Result |
| --- | --- |
| Complete Phase 0–5B chain, 64/128/256 MiB | PASS |
| Phase 5C PS/2 interactive, 64/128/256 MiB and no serial | PASS |
| Existing six USB fault/rejection cases | PASS |
| MSI-X command error and completion timeout cleanup | PASS |
| USB-only INTx, 64/128/256 MiB | PASS |
| USB-only MSI and MSI-X, BIOS and UEFI | PASS |
| Both capabilities, BIOS and UEFI, MSI-X preference | PASS |
| Full-speed keyboard and raw UEFI USB image input | PASS |
| Two xHCI controllers, unique MSI-X vectors 0x50/0x51 | PASS |
| PS/2 typing after LAPIC/MSI-X initialization | PASS |
| Bounded polling then IRQ restoration | PASS |
| Framebuffer C layout (66 cases), glyphs, no-VGA, no-serial | PASS |
| Raw USB UEFI boot, GPT/FAT32/boot-file positive/negative inspection | PASS |
| Final normal-image MSI-X keyboard test, zero polling | PASS |

QEMU used xAPIC on BSP APIC ID 0, an UC MMIO mapping from IA32_APIC_BASE,
LINT0 ExtINT virtual wire, TPR 0 and spurious vector 0xff. Existing x2APIC mode
is supported with an eight-bit destination limit, but was not exercised.
No IOAPIC framework, SMP, USB mouse/storage or hub support was added.

MSI-only, MSI-X-only, and final both-capability normal keyboard runs each recorded
946 xHCI ISR calls, 935 HID reports, zero polled events, zero USB errors/drops,
and exact PMM recovery. Single-controller message vector was 0x50.
The dual-controller run used 0x50 and 0x51; its keyboard controller recorded 946
ISRs, while the controller without a connected device recorded zero.

The PS/2/LAPIC run delivered 1,725 keyboard IRQs and 3,450 PIT ticks, with exact
PMM recovery and zero invariants failed. Its empty USB controller used MSI-X 0x50.
The polling image enumerated with 11 polled events and zero ISRs, then restored
interrupt enable and delivered 935 ISRs / 935 HID reports. Normal images never
consume completion events by polling.

## Verification history

All assertions were run across the full chain and resumed gates. The first full
attempt caught a QMP halt snapshot taken inside the PIT ISR after guest completion.
Smoke now retries that snapshot at most 20 times and still requires the original
HLT/IF checks. A later Phase5C gate caught an erroneous new overlap fixture: one
capability was outside the linked list. The fixture now links overlapping bodies
and passes. The remaining Phase5C/6A gates were resumed without repeating the
already-passed Phase0–5B chain. An internal resume script needed its build-path
scope initialized; this did not change a kernel or regression assertion.

The new mixed PS/2/LAPIC test initially assumed legacy-only welcome coordinates.
USB diagnostics are intentionally retained before welcome. That additional mode
now clears through PS/2 and checks rendering before the full typing/timer/recovery
sequence. Original legacy welcome checks remain unchanged. The corrected mixed
case and polling case passed, followed by standalone regressions and normal-image
restoration. No default Phase6A wrapper gate was removed.

Detailed serial/count evidence, transcripts and hashes are in
`build/verification/phase6a-msi-artifacts.json` and the adjacent `seyrix-msi-*.log`
files. The final normal raw USB image is `build/seyrix-usb.img` (128 MiB);
its actual on-image EFI/kernel/initramfs/config contents were independently checked.
