# Phase 7D physical black-screen investigation

## Status and evidence

The physical cause remains UNCONFIRMED. No physical execution was performed here. QEMU success does not establish target-PC success. The new image fixes silent initialization and removes checkpoint timing/display interference; it is a diagnostic candidate, not a verified physical cure.

Compared retained completed artifacts: optimized 203633, checkpoint 204713, raw serial 210948 and corrected optimized 212008 on 2026-10-09. The exact physical USB readback hashes have not been supplied. Full comparison metadata is in the new artifact's `comparison-evidence.json`.

- Raw-serial and corrected images have identical kernel source files and the same toolchain configuration hash. Both compile with O2, identical target/architecture flags, linker script and section layout. The serial macro changes.
- Loaded `.text` addresses and sizes are identical; 15 bytes differ, comprising the serial immediate and serial-string references. `.rodata` has 165 differing bytes from literal/string placement; its address and size are unchanged. Requests, data and BSS addresses/sizes are unchanged. Debug/path metadata differs as expected. No early-boot instruction-path change explains the physical result.
- The checkpoint build enables `SEYRIX_EARLY_FB` plus `SEYRIX_BOOT_TRACE`, activates a separately validated early framebuffer probe, and previously ran 30,000,000 pause instructions at every checkpoint. Its successful physical report cannot distinguish a timing effect from execution/layout or framebuffer effects.
- AHCI COMRESET already uses readback of posted assertion plus two timer boundaries, then bounded link/task-file readiness checks. IDENTIFY waits on IRQ completion with an IRQ-masked predicate/block/wake protocol, bounded timeout and retained/quarantined DMA on uncertainty. These mechanisms are unchanged. Existing AHCI host lifecycle, faults and link-recovery tests pass; no new hardware synchronization bug has been demonstrated.
- TTY initialization previously followed AHCI, cleared the framebuffer, and ran keyboard/USB initialization before any report text. A stall there hides execution progress behind a blank screen. There was no evidence that the failing physical image actually completed authorization.
- Optimized rendering initializes invalid rows, flushes on writes and fences pixel stores. Direct checkpoint painting after console initialization bypassed the renderer's displayed-cell cache, leaving inconsistent repaint ownership. The new path prevents this interference; it does not explain the non-instrumented image's physical failure by itself.
- Reviewed framebuffer ownership/page-map validation, bounded console reservations, dirty-row invalidation, IRQ-masked console serialization, scheduler block/wake, IDENTIFY DMA capture and report match-count paths. No physical deadlock, memory-corruption source or cosmetic-only cause is established. Existing safety checks remain intact.

## Changes

TTY and ordinary console output now initialize before AHCI discovery. Progress lines identify AHCI entry/return, PS2 return, USB entry/return and report generation. They remain in keyboard scrollback. The report continues through the optimized renderer without a forced repaint or checkpoint overlay.

Early checkpoints touch a bounded 56 by 36 pixel corner at most, after the existing aperture/mapping checks. They have no artificial pause, UART call, allocation, console lock or scheduler operation. IRQ state is saved/restored. Painting stops when the console initializes. Existing stage 36 means report returned and review bootstrap is about to block, not an on-screen overlay.

`framebuffer_boot_evidence` retains magic, latest stage, visited-stage bitmap, timer ticks, console-ready, report-complete, painted-cell count and pixel-byte count. QEMU reads the symbol from the packaged ELF and checks this record independently of serial/video. The existing 120-second trace watchdog remains; no new storage polling/completion fallback was added.

The generator enables early visibility by default. `-NoBootVisibility` builds a control with both early-probe/trace macros disabled; ordinary progress/report behavior is the same. Both builds retain corrected serial `7FEF070A0C0800285881`, geometry, absent-WWN policy, exact controller/port, uniqueness, capability and protected-disk rules. No physical write/flush callbacks, authorization, destructive confirmation or scratch-write symbols are linked.

## Artifacts and tests

Primary image (128 MiB, GPT/FAT32 x64 UEFI):

`build/physical-phase7d-optimized-auth-diagnostic-20261009-213904/seyrix-phase7d-optimized-auth-diagnostic-uefi.img`

SHA-256: `71B1A9CF2EFB943D88E4BD97A820A7938463CE1CEBBCC5642CEBA86491FA5E19`

Control without checkpoint instrumentation:

`build/physical-phase7d-optimized-auth-diagnostic-20261009-213820/seyrix-phase7d-optimized-auth-diagnostic-uefi.img`

SHA-256: `1D0C5E0E16B6F64158D6C2FEC34D7734484A6A96A327978BE3FF67AA3E6FFFF3`

Both pass five packaged authorization tests: default topology, USB-only keyboard, exact topology, duplicate identity and old-serial mismatch. Exact corrected identity has one match; topology, duplicates and old pin are rejected. Fixtures remain hash-identical and QMP confirms zero disk writes/flushes. The primary also passes delay-free boot evidence with/without COM1: all required stages visited, ordinary report glyphs visible, report completion, keyboard scrollback/ignored typing, IRQ-enabled HLT and zero writes/flushes. The separate non-instrumented control proves QEMU report generation does not depend on checkpoints.

PASS: complete existing host and read-only QEMU suite `tests/ConsoleReadOnlyRegression.ps1` (exit 0; saved results PASS). Evidence logs: `phase7d-black-screen-readonly-regressions.log`, `phase7d-black-screen-final-image.log`, `phase7d-black-screen-no-instrumentation.log`. Packaged source snapshot, manifest, kernel map, screenshots, register dumps, RAM boot evidence and blockstats are alongside each image. No destructive acceptance image was produced or executed. The existing destructive image still matches its saved SHA-256 `EDA05B76643AEDCFAE77C00F826DC50B6FBE4BE14187C28FB7847BC995BD06CF`.

## Physical procedure

1. Verify the primary image hash (`Get-FileHash -Algorithm SHA256`), flash a spare USB with a raw-image writer, and use its readback verification. Select that USB explicitly in the target PC's x64 UEFI boot menu.
2. Record video from before kernel entry. Early two-digit checkpoints may pass too quickly to read; there are no pauses. Once initialized, the ordinary console should show `Console ready; starting AHCI discovery/IDENTIFY.`
3. If execution stops, record the last number, progress line or panic screen and elapsed time. AHCI line without return localizes storage discovery/IDENTIFY; PS2/USB lines localize keyboard/controller initialization. Wait up to two minutes for the existing watchdog. A completely black screen remains an unresolved early execution/display failure, not evidence of successful authorization.
4. At `AUTHORIZATION REPORT COMPLETE -- NO WRITE OR FLUSH; REVIEW READY`, use Page Up/Page Down/End. Photograph corrected serial, raw/canonical consistency, geometry, WWN absence, controller `0000:02:00.1`, port 4, state/capability rows, match count 1 and combined PASS. Capability flags do not mean writes/flushes are enabled.
5. If COM1 is available, capture 115200 8N1 serial output. A completed serial report with blank video separates execution completion from display failure; absence of serial evidence does not establish a display-only fault.
6. Repeat a cold boot with the control image under the same setup, recording its hash and last progress line/report. Differences between primary and control would show instrumentation affects behavior and require further investigation. Neither contains artificial checkpoint pauses. Compare with the existing known-working checkpoint image only if needed; its legacy delays are a timing confound, not a fix.
7. Power down after recording evidence. Physical success must be confirmed on the target PC. Do not run a destructive acceptance image.
