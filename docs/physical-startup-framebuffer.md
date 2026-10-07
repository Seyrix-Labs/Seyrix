# Frozen post-Stage-11 startup localization — 2026-10-07

**Completed physical evidence:** startup 12,18,21,23,24 all PASS, as do stages 5,7,9,11. Boot/startup localization is closed. Continue with [ordinary console visibility diagnostics](physical-console-visibility.md); the test order below is historical.

The user's physical results are Stage 5 cyan PASS, Stage 7 violet PASS, Stage 9 white PASS and Stage 11 dark green PASS, with NVMe disabled. Descriptor checkpoints 01 and 20 also PASS. Descriptor initialization, boot validation, PMM, page-table preparation, CR3, post-CR3 framebuffer translation, ACPI/PCI startup, guarded-stack entry, IRQ subsystem and timer/interrupt bootstrap are closed for this investigation. The black-screen regression is after Stage 11. No fix is proposed here.

## Images and physical test order

All 24 independent raw UEFI images are in `build/verification/physical-startup-framebuffer/`. Names are `startup-NN-boundary.img`; the table below gives each boundary suffix. Each is built with `-EarlyFramebufferDiagnostic -BootCheckpoint 0 -StartupCheckpoint N -DisableNvme`, descriptor checkpoint 0, normal test mode, no regression mode, no NVMe diagnostic clear suppression, no Phase 7A test mode and no forced USB fallback. The normal initialization sequence remains intact, including both potential clears, preemption, drivers and real shell execution. Storage code and Phase 7A are unchanged.

Use a binary split rather than flashing every image in sequence:

1. Start with **12 (`after-tty`)**. Failure: test **6 (`before-initramfs`)**. Pass: test **18 (`after-fallback-clear`)**.
2. If 6 fails, test **3 (`before-scheduler`)**; if 6 passes and 12 fails, test **9 (`before-console-reset`)**. If 18 fails after 12 passes, test **15 (`before-usb`)**; if 18 passes, test **21 (`before-shell-launch`)**.
3. Keep narrowing the remaining numbered interval at its midpoint until there is an adjacent passing/failing pair. Stage 11 is checkpoint 0, already physically PASS. If the upper endpoint is not yet tested, it is an unknown endpoint, not a presumed failure.
4. If the later images pass, continue to **23 (`before-ring3-entry`)**, then **24 (`shell-ready`)**. If 24 passes, no first failing boundary has been established through shell readiness: preserve that result and inspect later behavior or console rendering in a subsequent pass.

This uses at most five physical boots to find the first failed numbered checkpoint or establish that 24 passes, assuming a reproducible contiguous pass/fail boundary. Confirm the adjacent pair if observations conflict. Instrumentation/layout/timing can affect intermittent failures; do not force non-monotonic observations into a binary-search conclusion. A selected color means the checkpoint was reached; it does not prove that the preceding operation produced correct visible console output.

| ID | Boundary suffix | Exact location |
|---|---|---|
| 01 | before-syscall | Immediately before syscall MSR initialization |
| 02 | after-syscall | Immediately after syscall MSR initialization |
| 03 | before-scheduler | Immediately before scheduler initialization |
| 04 | after-scheduler | Immediately after scheduler initialization |
| 05 | before-preemption | Before enabling scheduler preemption |
| 06 | before-initramfs | After enabling preemption and the NVMe-disabled return; before initramfs mount |
| 07 | after-initramfs | After successful initramfs mount |
| 08 | before-tty | Immediately before TTY initialization |
| 09 | before-console-reset | Inside the first console clear, before resetting row/column |
| 10 | before-console-clear | After row/column reset, immediately before ownership check and pixel-clear loop |
| 11 | after-console-clear | Immediately after the pixel-clear loop (or the no-owned-mapping early return) |
| 12 | after-tty | After TTY initialization publishes its ready flag |
| 13 | before-ps2 | After keyboard buffer initialization, immediately before PS/2 initialization |
| 14 | after-ps2 | Immediately after PS/2 initialization |
| 15 | before-usb | Immediately before USB initialization |
| 16 | after-usb | Immediately after USB initialization, before PMM logging |
| 17 | before-fallback-clear | Before the existing `!usb_present` conditional console clear |
| 18 | after-fallback-clear | After that conditional, whether executed or skipped |
| 19 | before-shell-load | Before process creation, opening `/bin/sh` and loading its ELF |
| 20 | after-shell-load | After successful ELF load and file close |
| 21 | before-shell-launch | Before `thread_create_user` |
| 22 | shell-thread-queued | Inside successful `thread_create_user`, after process/RIP/RSP assignment, before restoring IRQs; the shell cannot run first |
| 23 | before-ring3-entry | User-thread trampoline, immediately before real userspace entry |
| 24 | shell-ready | First blocking stdin read in the real shell syscall path, after welcome text and `$ ` prompt writes |

The first normal startup reader/user thread is `/bin/sh`; no injected readiness syscall or modified userspace binary is used. 24 proves that userspace ran and reached stdin after issuing welcome/prompt writes; it does not independently prove that their glyphs were physically visible. 17/18 bracket a conditional: a PASS at 18 does not by itself prove the fallback clear ran. The clear in TTY initialization always runs in this diagnostic configuration.

## Checkpoint display and freeze guarantee

Only the selected **startup** checkpoint paints. Unselected startup hooks return immediately. The selected checkpoint disables interrupts, validates the saved framebuffer aperture against active page tables (including under the shell's CR3), samples console state, fills using saved validated width/height/pitch/bpp/masks, executes SFENCE and enters the existing CLI/HLT loop. It performs no serial logging, allocation or console work after painting. Earlier Stage 1–11 probe behavior remains intact. An unsafe saved aperture halts without speculative framebuffer writes; record the retained display as failure to confirm the selected checkpoint.

The main RGB is unique for IDs 1–24: `32+(ID*53)%192`, `32+(ID*97)%192`, `32+(ID*137)%192`. The eleven-cell top strip is all white because Stage 11 completed. The second strip, at one-quarter height, encodes a 32-bit value MSB first, white=1/black=0:

- Bits 0–7: selected checkpoint ID.
- Bit 8: console owns its framebuffer mapping.
- Bit 9: console pixel pointer equals the saved probe pixel pointer.
- Bit 10: dimensions, pitch, bpp and RGB masks equal the saved validated descriptor.
- Bit 11: physical address, byte length and aligned aperture bounds equal the saved values.
- Bit 12: row/column are within the console grid and the grid has at least one cell.

Expected healthy code is `0x1f00 | ID`. A missing state bit is useful evidence even if the unique checkpoint color appears. The probe deliberately uses its saved metadata, so corrupted console metadata cannot silently redefine its fill dimensions. Red exception and pink panic backgrounds retain existing meanings. Exact RGB, expected code and SHA256 are in `artifacts.json`, `FLASH-ORDER.md` and `SHA256SUMS.txt`.

## Console/state audit against clean HEAD ec9bc8e

The current `pixel` address calculation is `pixels + y*screen.pitch + x*(screen.bpp/8)` with dimension bounds and volatile byte stores. `framebuffer_console_clear` resets static row/column and writes every visible pixel black; padding bytes are not cleared. Console output derives columns as width/12 and rows as height/16, and scrolling uses pitch. These calculations, clear loop, console cursor state, font and scrolling match clean HEAD; no new post-HEAD dimension/pitch assumption was found in these functions. The current instrumentation adds boundary calls only.

The TTY's static edit/complete arrays, counters and reader state begin zeroed, matching clean HEAD. `tty_init` publishes `initialized=true` after its clear; it does not allocate or reinitialize a backing text buffer. Its pre-existing post-HEAD change conditionally suppresses the clear only for `SEYRIX_NVME_DIAGNOSTIC`, which is off here. `keyboard_init` is bracketed separately from PS/2 initialization. No new framebuffer ownership assignment exists after Stage 11 in the inspected startup path: `framebuffer_owned` sets the pointer earlier; this pass samples state without modifying it. These source observations are not a physical diagnosis or fix.

## Verification and reproduction

Run `./tests/StartupFramebuffer.ps1` to rebuild and verify all checkpoints. An optional `-Checkpoints 1,2` rebuilds selected IDs and updates their existing manifest entries. Each raw image is reopened for GPT/FAT32/UEFI and boot-file-content validation. QEMU uses UEFI USB boot with COM1 absent, checks exact RGB/stage/code pixels and stable frames, and records CPU registers proving HLT=1 and IF=0. Each image has a matching ELF and evidence folder. Normal ELF/ISO/raw deliverables are restored in `finally`. Physical classifications remain pending; QEMU is not a physical acceptance oracle. No physical device is written.
