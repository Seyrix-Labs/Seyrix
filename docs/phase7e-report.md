# Phase 7E — Native System Power Management

## Architecture

Phase 7E adds a single kernel power coordinator reached through syscall 16. The shell exposes `reboot`, `shutdown`, `poweroff`, `reboot --firmware`, and `power status`. A request is admitted once, writable root block devices are flushed, storage controllers are quiesced, interrupts are disabled only at the final hardware stage, and the selected mechanism is attempted. Flush failure refuses the operation. Seyrix still has no dirty-page/writeback subsystem, so the coordinator states that filesystem durability is incomplete.

The implementation stops at Phase 7E. It does not add filesystem or GUI work and does not invoke the Phase 7D acceptance writer.

## Files

Added `kernel/firmware/power.c`, `kernel/include/seyrix/power.h`, `tests/phase7e_host.c`, `tests/phase7e_qemu.py`, `tests/Phase7E.ps1`, and this report. Updated ACPI discovery, x86 I/O primitives, Limine firmware-type capture, the syscall ABI/dispatcher, libc wrappers, the shell/help text, and the build source list.

## ACPI and hardware mechanisms

FADT discovery now requires a valid SDT header, bounded length, and checksum. Reset and PM1 GAS descriptors accept only System Memory or System I/O, nonzero addresses, zero bit offsets, 8/16/32-bit access sizes, widths contained by the access, non-wrapping addresses, and single-page MMIO accesses. Reset additionally requires an 8-bit register. MMIO is mapped uncached only for the operation and uses compiler barriers plus `mfence` before and after access.

The AML support is deliberately small: it recognizes only a static root `Name (_S5_, Package (...))` with integer sleep types. It is not presented as a general AML interpreter. Missing, malformed, or out-of-range values disable S5. PM1 control values are read-modify-written using the FADT layout; no fixed S5 value or QEMU power-off port is used.

Reboot order is validated FADT reset, bounded i8042 reset, then the architectural PCI reset-control port. Shutdown uses validated ACPI S5. A failed sequence halts in a controlled state.

## UEFI

Limine firmware type is validated and retained, so status distinguishes BIOS and UEFI. The current boot architecture does not preserve and transition EFI runtime descriptors with `SetVirtualAddressMap`; therefore runtime services are deliberately unavailable. No Boot Service or stale firmware pointer is called after boot. `reboot --firmware` reports a BIOS-specific error on BIOS and a runtime-mapping error on UEFI, and does not silently reboot or write NVRAM. BIOS boot remains supported.

## Diagnostics

`power status` reports boot mode, validated ACPI/FADT presence, validated-but-untested reset and S5 capabilities, UEFI runtime and firmware-setup availability, and selected mechanisms. “Validated” and “untested” are kept distinct.

## Tests and evidence

Run with:

```powershell
.\tests\Phase7E.ps1
```

The host fixture passes malformed FADT length/checksum, unsupported GAS space, nonzero GAS offset, and malformed/missing `_S5` rejection. The QEMU harness boots both SeaBIOS and EDK2 configurations, exercises status and unsupported firmware setup, and observes QMP `RESET` and `SHUTDOWN` events for the actual reboot and S5 paths. It does not infer success from lost console output. The ISO is read-only and the test attaches no writable data disk, so the power tests issue no disk writes and cannot alter a test image.

Result on 2026-10-10: host PASS; BIOS QMP reset/shutdown PASS; UEFI QMP reset/shutdown PASS; firmware-setup refusal PASS. The normal build also passes. See the final task handoff for the separately run regression commands and any remaining unverified suite.

## Storage safety

Only already-authorized writable root block devices are flushed. The coordinator neither enables writes nor changes disk identity/authorization policy. Failure, timeout, offline, ambiguous write state, or unsupported flush on a writable device refuses power-down. Existing driver command timeouts bound submitted I/O. Phase 7D physical acceptance artifacts and image-generation paths are untouched.

## Physical validation procedure (manual, non-destructive)

Do not run this automatically. Boot the ordinary Seyrix image without enabling any physical acceptance mode.

1. Run `power status` and photograph or transcribe the complete capability report.
2. Run `reboot`; confirm the machine actually restarts and returns to Seyrix. Record PASS only after human confirmation.
3. Run `shutdown`; confirm fans/power state actually turn off. Record PASS only after human confirmation.
4. Power on, run `reboot`, and use the machine's documented setup key to confirm ordinary firmware setup entry still works; exit without changing settings.
5. If `power status` ever reports firmware setup as supported in a future runtime-enabled build, run `reboot --firmware` once and confirm direct setup entry. In this build the command must explicitly refuse.
6. Recovery: if a command reports failure and halts, wait 10 seconds, use the chassis reset/power button, boot normally, and re-run `power status`. If shutdown does not remove power, hold the physical power button only after the controlled halt message. No disk write test is required.

Physical reboot and shutdown remain **PENDING** until the user confirms actual hardware behavior.

## Phase 7E physical reboot hang correction (2026-10-10)

The shutdown boundary no longer submits NVMe Delete I/O Queue commands and waits for interrupt-driven completions. It freezes submissions, rejects outstanding ownership, requests normal shutdown with `CC.SHN`, polls `CSTS.SHST` with a fixed iteration ceiling, clears `CC.EN`, and polls `CSTS.RDY`. Failure disables PCI bus mastering and permanently quarantines the DMA regions. AHCI and VirtIO now return the same structured fail-closed result and distinguish a mounted-reference deferral from ambiguous in-flight DMA.

xHCI now has a bounded shutdown path. It stops topology/BOT producers, marks storage offline, checks request/ring ownership, masks interrupts, clears Run/Stop and interrupt enable, polls HCHalted, disables bus mastering, and retains all xHCI DMA through reset. No shutdown failure frees potentially active DMA.

All four controller shutdown entry points return `shutdown_result` with controller class, instance identity, terminal stage, success/deferred/timeout/failure state, native status, and DMA quarantine state. The power coordinator prints direct framebuffer checkpoints before and after each controller and reset stage. Any non-success halts with interrupts disabled; storage synchronization remains frozen and is never thawed after teardown begins.

FADT ResetReg accepts only an 8-bit register with undefined or byte access size. Reset writes are byte-sized for both System I/O and MMIO. ACPI, i8042, and PCI reset attempts are bounded and reported as issued-but-unconfirmed until the machine actually resets.

Verification passed: Phase 7E host parsing/synchronization tests; BIOS and UEFI QMP RESET/SHUTDOWN events; UEFI writable NVMe/AHCI/USB/VirtIO clean-inventory test; AHCI, NVMe, USB/BOT/xHCI, VirtIO host lifecycle/fault tests; all eight Phase 7D writable backend/sector/IRQ QEMU combinations with restoration hashes; production BIOS ISO and UEFI USB-image boot; and exact on-image boot-file comparison. The ISO and IMG were rebuilt from the same final kernel/initramfs artifacts. No physical storage was accessed.

Final artifact SHA-256:

- `seyrix.iso`: `ABEEECC6C1FD4F35231C0EBA733561FF8B4E1579311495F75C42A07623F974F5`
- `seyrix-usb.img`: `ADD69A341405DCD28BEECD69C1719F6BF579787DD6F0BEA252F92EE518E48A90`
- `seyrix-kernel.elf`: `B649E66E7A4B5BE2C749BC74FC8771FE41419E83E6AA5A26274CF3675AFECC23`
- `initramfs.sxr`: `4DB09ECF3DDB93024B3C63AE0D0260667CD6803CA4BC45B1D608A5B4281FB0A6`

The exact established code cause of the later hang risk was the interrupt-dependent NVMe queue-deletion sequence at the terminal power boundary. The earlier observed physical refusal remains separately established as a non-success writable-root synchronization result; the exact physical device/result remains unknown until captured by `power status`. Physical reboot testing is safe to resume using the documented non-destructive procedure, but Phase 7E remains incomplete until an actual machine has visibly rebooted and powered off.

## Known limitations and next phase recommendation

UEFI runtime mapping, `SetVariable`, `OsIndicationsSupported`, `OsIndications`, and `ResetSystem` are not implemented; direct firmware-UI entry is therefore unavailable. Device quiescence covers the native block-controller shutdown hooks but is not yet a universal driver lifecycle. There is no filesystem dirty-page writeback. AML support intentionally covers only the static `_S5` form.

Before a later phase claims UEFI runtime support, add immutable EFI descriptor capture, reserved runtime mappings, calling-convention thunks, `SetVirtualAddressMap` transition tests, pointer validation, variable-service failure injection, and NVRAM-write rate limits. Do not fold that work into filesystem development.
