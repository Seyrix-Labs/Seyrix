# Phase 6A engineering report

Date: 2026-10-06. Status: implemented and automated-tested USB2 root-port HID
keyboard path. **Phase6A final acceptance is not complete:
physical USB keyboard typing remains unverified.**

Repository inspection preceded edits. Existing uncommitted Phase0–5C changes
were preserved. No previous test wrapper was weakened or replaced.

## Implementation inventory

Created kernel headers `pci.h`, `usb.h`, `xhci.h`; `kernel/arch/x86_64/pci.c`
and `kernel/drivers/pci.c`;
`kernel/drivers/usb/usb.c`, `hid_keyboard.c`, `xhci.c`, `xhci_device.c`,
`xhci_ring.c` and private `xhci_internal.h`; tests `Phase6A.ps1`,
`UsbKeyboard.ps1`, `UsbNegative.ps1`; docs `pci.md`, `usb.md`, `xhci.md`,
`hid-keyboard.md` and this report.

Modified `kernel/core/main.c` to initialize USB without requiring PS/2 and
record resource counters; `keyboard.h`/`keyboard.c` for shared translation
and the first-input worker milestone; `ps2_keyboard.c` to reuse translation;
`scripts/Build.ps1` to compile the drivers and isolated test-only fault modes;
README and keyboard/architecture/roadmap/verification documentation.
Also updated the existing raw UEFI image writer (`UsbImage.cs`, `UsbImage.ps1`,
`New-UsbImage.ps1`) to include the required `/boot/initramfs.sxr`, and strengthened
`Inspect-UsbImage.ps1` to compare that file and reject mismatched contents. Existing
GPT/FAT corruption controls remain intact. This is host image packaging, not a
kernel USB storage implementation.

PCI uses bounded segment-zero mechanism-1 discovery and safely sized 32/64-bit
MMIO BARs. xHCI validates capabilities and firmware ownership, stops/resets,
installs explicitly physical PMM-backed rings/contexts/scratchpads, registers
PIC INTx and starts. Root USB2 ports enumerate bounded EP0 descriptors and
select a Boot keyboard. An eight-byte interrupt IN report produces press
transitions/modifiers through the shared queue/worker/TTY into native Ring 3
stdin. No alternate terminal stack or kernel shell was added.

Each root keyboard owns six resident DMA pages plus four controller pages;
scratchpads and MMIO page-table overhead are separate. Ownership, fences,
ring cycles, bounded ISR, completion matching, rejection rollback and quarantine
are detailed in xhci.md. No IRQ allocation, W+X changes or hosted dependency.

## Executed verification

The complete `tests/Phase6A.ps1 -SkipClean` wrapper passed under Windows
PowerShell 5.1.19041.7725; an earlier clean complete chain passed as well.
Tools: existing Clang/LLD 22.1.3 and QEMU 11.0.50
(`v11.0.0-12631-g54e84cdc7a`). No kernel runtime/tool dependency was added.
All Phase0–5C regressions passed, including strict compilation/ELF protections,
CPU faults/boot response rejection, PMM/VMM, timer/IRQ, scheduler and process
stress, syscall/VFS lifecycle checks, the 64/128/256 MiB PS/2 shell matrix and
framebuffer output with COM1 absent. No prior wrapper assertion was removed.

Final review corrected an overly restrictive SuperSpeed PSI check that could
reject an otherwise usable USB2 companion port on a USB3.1 controller. After
that isolated correction, the complete USB negative suite and all six USB input
configurations below were rerun under PowerShell 5.1, along with the 128 MiB
PS/2 interactive session and no-COM1 session. A production-parser fixture proves
Gen2 capabilities coexist with standard USB2 speeds and rejects invalid USB2
rates and overlapping capability entries. The earlier Phase0–5B code was unchanged.

| Final USB run | PMM before / after initialization | Shell baseline / final | IRQs | Reports |
| --- | ---: | ---: | ---: | ---: |
| BIOS, 64 MiB, high speed | 15452 / 15441 | 15441 / 15441 | 946 | 935 |
| BIOS, 128 MiB, high speed | 31803 / 31792 | 31792 / 31792 | 946 | 935 |
| BIOS, 256 MiB, high speed | 64505 / 64494 | 64494 / 64494 | 946 | 935 |
| BIOS, 128 MiB, full speed | 31803 / 31792 | 31792 / 31792 | 946 | 935 |
| UEFI ISO, 128 MiB | 20034 / 20023 | 20023 / 20023 | 946 | 935 |
| UEFI raw USB disk, 128 MiB | 19188 / 19177 | 19177 / 19177 | 946 | 935 |

Every USB run had zero IRQ1 acknowledgements, USB errors, unexpected events,
keyboard drops, final handles/process slots and kernel invariant failures.
Each run observed 30 stdin blocks. All initialization frame use is accounted:
10 DMA pages plus one MMIO page-table page, total 44KiB; no unexplained PMM
loss and exact lifecycle recovery. The PS/2 controller was physically absent
from each VM (`q35,i8042=off`), not merely unused by the injector.

Actual USB key injection executed help, ls /, cat /etc/seyrix-release,
echo usb works and hello; Shift/Backspace/punctuation/digits, blocked stdin
negative assertions, 20 repeated hello launches and a 250-character line also
passed. The repeated reports traverse hardware transfer/event ring cycles.

BAR, reset, CNR, capability, real command-error and completion-timeout fault
boots all reached the shell. Failed initialization rolled back DMA to zero;
the completed-command-error case retained only four owned controller ring/
DCBAA/ERST pages. No-controller PS/2 boots had zero USB PMM delta. Descriptor,
HID, ring-cycle, short-control-transfer, Setup-error, unexpected/stale completion
and held-report fixtures passed. All old GPT/FAT corruption controls and the
new mismatched-initramfs control passed on the raw disk image.

Evidence is in `build/verification/phase6a-complete-suite.log` (full 5.1 wrapper),
`phase6a-capability-suite.log` (post-correction repeats), `phase6a-initial-suite.log`,
`phase6a-final-targeted.log`, the preserved Phase1/2/5A/5B suite logs,
`phase6a-usb-*-{serial.log,counts.json}`, `phase6a-negative-*.log` and
`phase6a-artifacts.json`. Normal interactive `seyrix.iso` and corrected
`seyrix-usb.img` are restored and their on-image contents independently verified.

The startup investigation found that publishing ERSTBA with bus mastering
disabled prevents its immediate DMA read in QEMU; enabling DMA after zeroing
pages and before publication fixed that failure.

## Physical hardware

Read-only Windows host inspection found ASUS TUF GAMING B550-PLUS WIFI II,
AMD xHCI PCI IDs 1022:43EE and 1022:149C, and keyboard USB ID 320F:5000.
The present keyboard's PnP chain is HID → USB interface → composite device →
USB root hub → 1022:149C, with no downstream hub. The SteelSeries device's
keyboard collections and Logitech virtual keyboard are not evidence of separate
physical keyboards. This host has not been confirmed as the intended boot-test
machine, and Windows PnP topology is not a Seyrix USB enumeration/typing result.
No hub implementation is justified by this evidence.

The user supplied physical framebuffer evidence from two controllers:

```text
USB PHASE: xHCI MMIO mapped.
USB PHASE: reset complete, controller ready.
USB: no exclusive routable PIC INTx line.
USB: initialization failed: DMA quarantined, shell continues.
```

This proves discovery, BAR mapping, reset and readiness. Enumeration had not
started. The blocker is interrupt delivery; no descriptor, endpoint or HID
failure has been observed. The new BSP MSI-X/MSI path is described in
[usb-interrupts.md](usb-interrupts.md). Its physical selection, vector, ISR count,
enumeration milestones and typing result still require a new target-machine boot.
Phase 6A remains incomplete until that physical USB keyboard test succeeds.

## Known limits and scope

Segment zero legacy config only; BSP LAPIC MSI-X/MSI with exclusive PIC INTx
fallback; no IOAPIC framework, SMP, ACPI route interpreter or interrupt remapping.
Conventional MSI destinations must fit eight bits, including inherited x2APIC mode.
AC64 and 4KiB controller pages required; bounded conventional PCI capability
chains permit unordered links; xHCI register BAR at most 1MiB; two controllers/eight root devices;
scratchpad pool at most 64; standard USB2 speed IDs only; first configuration
and first alternate-zero keyboard interface; no hubs, SuperSpeed device path,
full hotplug, LEDs/Caps Lock or generated repeat. Unsupported devices are reported
and rejected. Quarantined DMA can remain permanently owned if stop/reset fails;
it is measured and cannot be freed while hardware might reference it.

**USB mouse, mass storage, generic HID parsing and every broader Phase6
subsystem were not started.** All kernel code remains freestanding C17 with
Clang x86-64 assembly and the Windows-native PowerShell build.



## BSP interrupt follow-up, 2026-10-06

The physical PIC-route blocker now has a tested MSI-X/MSI foundation. All original
and added regression gates passed across the full run and resumed gates, and the
normal raw USB image was restored and inspected. See
[measured interrupt report](phase6a-msi-report.md) for selection, vectors, ISR
counts, regression history and remaining physical acceptance.
