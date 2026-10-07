# Phase 6B.3 report

Status: COMPLETE. The focused BIOS/UEFI matrix and all supported Phase0–6B.2
regression targets passed. UEFI 64 MiB retains its documented pre-kernel Limine
limitation and is recorded as unsupported, not a kernel pass.

## Scope

Implemented modern PCI legacy INTx fallback through bounded ACPI routing and
BSP IOAPIC/LAPIC dispatch. MSI-X/MSI retain their preference. Full AML, broad
ACPI device configuration, ACPI power management, SMP, interrupt remapping,
IOMMU, hubs, mouse, storage, networking, audio and GUI work were not started.
Processor/power/thermal AML declaration envelopes are only skipped/traversed
for namespace structure; no corresponding subsystem or methods are implemented.
Phase 6A physical keyboard validation remains the project owner's prior result;
Phase 6B.3 physical-firmware routing has not been claimed as tested.

## Files

Created:

- `kernel/include/seyrix/pci_routing.h`
- `kernel/firmware/acpi_routing.c`
- `kernel/drivers/pci_routing.c`
- `tests/Phase6B3.ps1`, `tests/Routing.ps1`, `tests/SharedIntx.ps1`, `tests/RoutingNegative.ps1`
- `tests/routing_host.c`, `tests/routing_host.py`, `tests/shared_host.c`
- `tests/routing_qemu_fixtures.py`, `tests/qemu_routing_inject.py`
- `docs/acpi-aml.md`, `docs/pci-routing.md`, this report

Modified:

- `kernel/firmware/acpi.c`, `kernel/firmware/acpi_boot.c`, `kernel/include/seyrix/acpi.h`
- `kernel/drivers/pci.c`, `kernel/drivers/pci_irq.c`, `kernel/include/seyrix/pci.h`
- `kernel/arch/x86_64/ioapic.c`, `kernel/include/seyrix/ioapic.h`
- `kernel/drivers/usb/xhci.c` (generic IRQ diagnostics only)
- `kernel/core/string.c` (compiler-required overlap-safe `memmove` helper)
- `scripts/Build.ps1`, `tests/UsbKeyboard.ps1`, `tests/pci_host.c`, `tests/Phase6B2.ps1`
- `docs/pci-interrupts.md`, `docs/ioapic.md`, `docs/pci.md`, `docs/architecture.md`, `docs/verification.md`, `README.md`

The pre-existing untracked `kernel/arch/x86_64/.idea/` directory is untouched.

## AML subset and root discovery

[acpi-aml.md](acpi-aml.md) documents every supported or structurally skipped
opcode. DSDT/SSDT loading uses validated firmware references, checksums and
signatures; bytes and namespace metadata are copied into permanent bounded
static storage before temporary mappings are released. Limits are 128 KiB AML,
2048 nodes, 96-byte paths, 32 parse/evaluation frames, 16 roots and 1024 rows.
No routing heap/PMM allocator is added. Unsupported routing expressions,
malformed lengths, cyclic static Name/Alias references and capacity exhaustion
fail closed. Routing failure does not invalidate usable MADT/MCFG/message IRQs.

PNP0A03/PNP0A08 string/EISA `_HID` values identify roots. `_SEG`, `_BBN`, fixed
bus ranges in `_CRS`, namespace node and `_PRT` are associated. Overlapping
segment/bus ranges are rejected. Enumeration starts at these ACPI root bus
numbers as well as existing bridge/MCFG roots; nonzero configuration segments
still need ECAM. Root parsing/resolution at nonzero segment and bus numbers is
covered by native fixtures; QEMU live coverage uses segment zero.

## Routing, swizzling and assigned links

Four-element `_PRT` rows validate address, device/function, pin, source/index,
package bounds, duplicates, wildcard conflicts and incompatible GSI semantics.
Zero/empty source uses a direct GSI with PCI level/low/shareable semantics.
Named or string-path PNP0C0F sources use their current `_CRS` descriptor.
Interrupt Line is never a route source. Interrupt Pin accepts only 1..4; zero
and invalid bytes reject INTx setup.

Bridge ancestry uses configured primary/secondary/subordinate buses, a bounded
chain and conflict/cycle checks. Namespace `_ADR` associates each bridge. The
nearest matching `_PRT` wins; ascent rotates the pin by child device number:
`((pin - 1 + device) % 4) + 1`. Host tests exhaust INTA..INTD and all 32 device
numbers, exercise one/two bridges through the production resolver, test nearer
bridge tables and reject ambiguous/missing parents.

Assigned link resources support a single small IRQ or Extended Interrupt
consumer descriptor, descriptor SourceIndex, trigger, polarity and sharing.
Malformed/unassigned/multiple conflicting IRQ resources and dependent choices
are rejected. `_SRS` is never called and no route is selected from `_PRS`.
The safe `_PIC(1)` subset changes only a validated integer in the private
namespace; firmware hardware stores are unsupported.

A 128-entry segment/bus/device/function/pin cache stores successful resolutions.
It is boot-static and reset only during boot discovery; interrupt setup does not
reevaluate AML. Firmware tables themselves are fully cached/evaluated before
any device IRQ publication.

## Shared IRQ and ownership design

The generic PCI API tries MSI-X, MSI, then ACPI-resolved IOAPIC INTx. Drivers
keep their existing callbacks. For shareable level routes the PCI adapter reads
the function's Interrupt Status bit to decide whether to invoke/claim that
owner. Hardware must implement this modern PCI status bit correctly.

IOAPIC routes start masked, use dynamic vectors and physical BSP destination,
verify redirection readback and unmask only with software ownership installed.
The handle records BDF/pin, vector/GSI, IOAPIC chip/entry, trigger/polarity,
sharing and ACPI root/table/source/index. A shared group has eight bounded
registrations; there are 32 groups. Sharing requires compatible GSI/level/polarity,
and cannot join an exclusive route or an MSI/MSI-X vector.

Dispatch visits enabled owners, records total/claimed/unclaimed counts, then
returns to generic IRQ dispatch for exactly one LAPIC EOI. One owner's mask or
removal preserves other enabled owners. Callback-time mutations are rejected.
The last owner masks hardware and requires quiet remote IRR/delivery before
unpublished release or published-vector quarantine. Published group storage is
a tombstone; no stale owner callback survives successful removal.

At most four unclaimed diagnostics are emitted per group lifetime. A claimed
interrupt resets the consecutive-miss streak. At 1024 consecutive unclaimed
interrupts hardware is masked; an explicit owner unmask permits recovery.
Disabling a member does not clear another owner's storm gate.

The old Interrupt Line PIC fallback was removed: the supported APIC-mode
namespace supplies no independently validated PIC/ELCR routing contract. INTx
fails when firmware or IOAPIC resolution is unavailable. Existing ISA PIC/PIT/
PS2 paths are unchanged. A separately provable PIC PCI route is unsupported.

## Runtime and resource evidence

The final focused matrix passed on BIOS and UEFI with real q35 xHCI command
completion and USB-only Ring3 keyboard sessions. MSI and MSI-X were explicitly
disabled for each INTx case. Vector 0x50 and IOAPIC chip zero were used; the
resolved routes were level/low. These are actual device interrupts, not synthetic
dispatch. The second shared controller also completed a real hardware command.

| Route (both BIOS and UEFI) | GSI | Owners | Total = claimed = EOI | Unclaimed |
| --- | ---: | ---: | ---: | ---: |
| Direct `_PRT` firmware fixture | 23 | 1 | 947 | 0 |
| Untouched assigned link, root bus | 23 | 1 | 947 | 0 |
| Assigned link, one bridge | 21 | 1 | 947 | 0 |
| Assigned link, two bridges | 20 | 1 | 947 | 0 |
| Two real xHCI functions sharing a link | 23 | 2 | 948 | 0 |

Every session recorded zero polling, unexpected events, USB errors, storm masks,
open VFS handles, remaining process slots and invariant failures. PMM baseline
and final values matched exactly. One controller retained ten DMA pages and two
architecture MMIO page-table pages; the additional shared controller retained
four DMA pages and one MMIO page-table page. The startup PMM delta matched those
explicit resident allocations. INTx retained one/two expected live PCI IRQ
handles, zero MSI-X table pages and zero unexpected vector quarantines.

Five live negative DSDT cases (missing `_PRT`, malformed row, unsupported opcode,
conflicting route and malformed package length) passed on both BIOS and UEFI:
INTx setup failed closed, PS/2 remained usable, and no DMA allocation survived.
Retained architecture mapping pages were included in exact PMM accounting.
MSI-only, MSI-X-only and both-enabled USB tests passed on both firmware paths;
both-enabled selected MSI-X. MSI-X also worked with invalid routing AML.

The 44 native routing fixtures passed, including all four pins/all 32 device
rotations, production bridge ancestry, nonzero segment/root bus, assigned links,
namespace/capacity/resource failures and unsafe `_SRS` rejection. The production
IOAPIC/IRQ register-model suite passed shared registration/removal, compatibility,
1024-miss storm containment/recovery, exact single-EOI dispatch, unpublished
rollback/reuse and published-vector quarantine with late-vector handling.
These synthetic ownership tests supplement the live evidence above.

Raw serial logs, firmware injection records and the focused result are stored in
`build/verification/phase6b3/`; native routing results are in
`build/verification/phase6b3-host.json`. Direct and negative cases use the bounded
[firmware fixture procedure](pci-routing.md#firmware-fixture-method); default link,
bridge and sharing cases use untouched QEMU firmware.

## Regression results

Phase0–6B.1 passed the full chain, including 64/128/256 MiB boot/runtime,
PS/2 shell sessions, userspace/process/filesystem stress, boot-image checks,
USB keyboard and failure rollback, MSI/MSI-X preference, BIOS/UEFI APIC proof,
framebuffer/no-COM1 and no-VGA. Phase6B.2 passed native PCI tests and both ECAM
and mechanism #1 runtime matrices, real dual-controller message dispatch,
MSI and forced INTx sessions, resource accounting and final image inspection.

The full-chain invocation reached Phase6B.2 and encountered a harness race:
it classified a partial serial prefix of the known UEFI 64 MiB Limine panic
before the complete message arrived. The harness now waits only for that exact
prefix, within the existing boot deadline; an incomplete/other panic cannot
be counted as unsupported or passed. Phase6B.2 was rerun to completion with
`-RuntimeOnly`. Kernel source stayed unchanged throughout these regression
runs. Logs are `phase6b3-regression-final.log` (Phase0–6B.1) and
`phase6b3-regression-6b2.log` (complete Phase6B.2), under
`build/verification/phase6b3/`. The earlier aborted attempt is retained as
`phase6b3-regression.log` and is not counted as a pass.

UEFI 64 MiB stops in pinned Limine before kernel entry in the existing APIC/PCI
matrices; this is explicitly UNSUPPORTED. BIOS 64/128/256 MiB and UEFI
128/256 MiB passed. The focused Phase6B.3 live matrix uses 128 MiB on BIOS/UEFI.
All required test scopes therefore passed on supported targets. The aggregate
record is `build/verification/phase6b3/full-results.json`.

The final ordinary kernel/ISO build was restored and its static ELF and
initramfs inspections passed. Full AML, ACPI power management, SMP and all
excluded hardware work were not started.

## Unsupported firmware forms

Dynamic `_PRT` construction, VarPackage evaluation, locals/arithmetic/loops,
operation-region or field reads/writes, dynamic `_CRS` builders, general method
calls, dependent resource alternatives, ResourceSource tails in Extended IRQ
resources, link programming/rollback through `_SRS`, `_CID`-only identities,
general `_PIC` methods, hotplug/invalidation, interrupt remapping and SMP are
unsupported. i440fx's dynamic IQCR/PIRQ link form is rejected. Static/return-only
assigned links, constant direct routes and q35 APIC GSI links are supported.
No broad ACPI initialization or power management was started.
