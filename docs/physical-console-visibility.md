# Physical console visibility investigation — 2026-10-07

**Closed by physical PASS:** the user reports real shell text with the untouched freeze, and normal console plus keyboard input with the ordinary NVMe-disabled control. Ordinary startup/rendering with NVMe disabled is physically PASS. No further framebuffer localization is required. Continue with the [ordinary NVMe-enabled physical image](physical-nvme-enabled.md).

The user physically passed stages 5,7,9,11 and startup checkpoints 12,18,21,23,24. Startup localization is closed. The instrumented machine reaches real `/bin/sh`, issues welcome/prompt writes and enters the first stdin wait path. Those checkpoint fills did not prove that the console text itself was visible. This investigation tests ordinary renderer visibility without replacing its output. No speculative fix has been made.

## Flash these first

All images are in `build/verification/physical-console-visibility/`. Every image keeps NVMe disabled, normal startup, normal console clears, the same userspace binaries and the configured pinned loader. EarlyFramebuffer, startup and descriptor checkpoints, regression mode and NVMe diagnostic clear suppression are all off. The initial ordinary A–D bands still execute as they do in the ordinary build; there are no added direct fills or Stage 1–11 paints/delays.

1. **`console-01-prompt-untouched.img`**: after the shell's welcome, extra newline and `$ ` writes have returned, freeze at its first stdin wait. The hook only disables interrupts and enters CLI/HLT. It performs no framebuffer read, pixel store, clear, marker, cursor update, extra mapping validation or serial output. It leaves the framebuffer untouched.
2. **`console-02-prompt-normal-marker.img`**: the same freeze point, but write `[VIS]` at the current console cursor through **`framebuffer_console_put`**, then halt. This uses the existing font, foreground color, pixel pointer, dimensions, pitch, masks and cell renderer. It does not use the direct diagnostic fill.
3. **`console-00-ordinary-nvme-disabled.img`**: an ordinary running control with the same source and NVMe disabled. It has no freeze/trace hook. Test it if the frozen text is visible but the ordinary image remains black, to establish the frozen-versus-running distinction with matching inputs.

Report welcome text, `$ `, marker and any USB diagnostic lines actually visible; do not classify by monitor activity. USB startup may have already written diagnostic lines, so the shell need not be at the top left. A visible marker proves the normal renderer can paint at that moment; it does not alone prove that earlier prompt glyphs were correct. Both minimal images black keeps renderer/state/scanout visibility open, rather than reopening closed startup intervals. Untouched text visible while control is black points to a later or timing/layout-dependent difference; it does not identify a cause by itself.

## Individual output operations and tracing

| Image | Stop/output behavior |
|---|---|
| `console-03-after-welcome-write.img` | Freeze after the normal renderer consumes the first user write, the welcome string. |
| `console-04-after-welcome-newline.img` | Freeze after the second write, the newline emitted by `puts`. |
| `console-05-after-prompt-write.img` | Freeze after the third write, `$ `. |
| `console-06-trace-prompt-untouched.img` | RAM trace before/after each user write and at readiness; read-only snapshots, then untouched freeze. |
| `console-07-trace-normal-marker.img` | Same trace, plus `[VIS]` through the normal renderer and a final snapshot. |
| `console-08-trace-after-100-ticks.img` | Capture readiness, preserve the incoming IF=0 syscall context, let normal stdin blocking/scheduling proceed, then freeze in the PIT handler after 100 ticks, approximately one second. No marker. |

03–05 stop after the renderer loop, before the existing serial mirror and syscall return. Kernel/driver diagnostics do not count as shell operations: the operation hooks run only for a current userspace process. 06–08 keep RAM counters for renderer characters, actual byte stores, foreground stores/readback mismatches, console clears and scrolls. Each output operation has separate store deltas. Snapshots record ownership, pointer, dimensions, pitch, bpp, all masks, physical address/length/aligned aperture, active CR3, row/column, active translation counts/permissions, safe range validation, full-aperture hash and nonzero bytes. The baseline is captured after ordinary framebuffer ownership transfer. The trace never paints status codes or emits additional serial messages.

Trace symbols are retained in matching ELFs; `framebuffer_visibility_evidence` is a RAM-only structure. QEMU extracts it through the monitor to `evidence.bin` and `evidence.json`. Physical RAM evidence has **not** been retrieved; these traces do not magically report physical state without a debugger or another evidence channel. The minimal images are the primary visual experiment. Trace snapshots/page walks/readback and counters add substantial work and memory/layout changes, so trace passes cannot establish ordinary timing behavior.

## Actual shell write path

`/bin/sh` calls `puts("Seyrix\n\nWelcome to Seyrix\nType 'help' for available commands.\n")`, which calls libc `print`/`write(1,...)`, then `putchar('\n')`; `print("$ ")` is the third write. The SYSCALL gateway dispatches stdout to `tty_syscall`, validates/copies the user data and calls `tty_write`. `tty_write` passes each byte to `framebuffer_console_put`, then mirrors it to optional serial. The console clears a 12×16 character cell and draws its bitmap glyph through `text`/`pixel`, writing volatile bytes at `pixels + y*pitch + x*(bpp/8)`. Foreground is packed RGB 230,230,230 using the saved screen masks. The subsequent read calls `tty_read`; readiness freezes at the first empty-input branch.

In final no-COM1 UEFI QEMU tests, the renderer received exactly **65 shell characters** across three operations. Per-operation byte-store deltas were **54,336 / 0 / 1,808**, with foreground-store deltas **9,792 / 0 / 272**. The newline changes the cursor without pixel writes. Foreground readback mismatches were **0**. Ownership remained true, pointer and descriptor/aperture values matched the baseline, and every active framebuffer page was writable/supervisor/NX at the expected physical address before and after every write and at readiness. These are emulator observations, not physical acceptance claims.

## Post-prompt overwrite audit

The startup clears are inside `tty_init`, and the later `!usb_present` fallback conditional; both occur before shell loading. After the prompt, a clear can be explicitly requested by userspace via `SEYRIX_SYS_TTY_CLEAR`. Normal glyph output clears individual cells, and reaching the bottom row scrolls. USB diagnostic output can still call the console renderer after startup (input-delivery/topology notifications), and keyboard input echoes through TTY. NVMe and ACPI/LAPIC diagnostic console writers were also located; NVMe remains disabled here. `framebuffer_boot_message` is reached by the regression continuation, not by the ordinary blocked-shell path. No unconditional post-prompt clear was found by this source audit.

The final delayed QEMU trace saw **100 timer ticks**, no additional pixel stores or clears, and an unchanged **full-aperture hash** between readiness and the delayed freeze. There was no injected keyboard input or hotplug. This excludes an overwrite during that emulator observation window only; it does not exclude a physical event, device-specific later writer, raw alias/DMA write or behavior after the window.

## Ordinary versus diagnostic differences

`layout-comparison.json` records each ELF entry, PT_LOAD addresses/flags/sizes/alignment and hashes; matching linker maps are retained. All current images use the same configured clang target, `-O2`, freestanding flags, kernel code model, no red zone and general-register-only compilation. Compiler assembly for **`framebuffer_console_put` and `framebuffer_console_clear` is identical** between ordinary mode 0 and minimal untouched mode 1. This does not imply that all linked addresses or physical allocations are identical.

Current PT_LOAD memory totals are 1,137,691 bytes for ordinary mode 0, 1,137,723 for untouched mode 1, and 1,137,771 for marker mode 2. The earlier successful color checkpoint 24 image had 1,140,411 bytes and included EarlyFramebuffer state, direct fills, finite PAUSE delays, safe mapping checks and descriptor diagnostic behavior. Its physical pass therefore cannot be treated as a proof about ordinary startup timing or actual glyph visibility. The new minimal pair omits those mechanisms. Trace modes add a RAM evidence structure, counter updates, framebuffer reads and mapping walks, changing BSS, code, loader placement and execution timing. ELF entry remains `0xffffffff80001700` in these saved images; full segment layouts are in the comparison artifact.

The normal renderer's ownership, address arithmetic, pitch/dimension assumptions, masks, font and scrolling logic match clean HEAD apart from opt-in hooks/counters. No dimension/pitch correction or framebuffer state repair was applied. Ordinary inactive hooks compile out. Architecture and Phase 7A/storage logic remain unchanged.

## Artifacts and verification

`artifacts.json`, `SHA256SUMS.txt`, matching `.elf`/`.map` files, QEMU commands, screenshots, register dumps and per-image results are retained beside the raw images. QEMU checks actual ordinary glyph pixels and marker pixels, frame stability, HLT=1/IF=0 for frozen variants, and detailed RAM evidence for trace variants. The ordinary control is externally stopped only by the QEMU harness to capture its running display; its physical image continues normally. All nine final variants passed. The normal restored build also passed shell/hello/clear checks with COM1 absent. QEMU evidence does not replace the requested physical visibility results.

Reproduce with `./tests/ConsoleVisibility.ps1`; `-Modes 6,7,8` updates selected manifest entries. The builder restores normal default ELF/ISO/raw outputs in `finally`. No physical device is written. During harness development the delayed hook initially restored IF incorrectly; this instrumentation error was corrected to preserve the real syscall flags before producing its final verified image. No kernel regression fix has been attempted.
