# Physical console validation (acceptance pending)

Ready artifact: `build/physical-console-20261009-200452/seyrix-console-validation-x64-uefi.img`

SHA-256: `2A3001656F7E952F075C44E72F52F0433F4E02FEF7132DE8AADAF9724F86CAD7`

Build a separate image with `scripts/New-PhysicalConsoleImage.ps1`. It builds
from an isolated source snapshot and does not replace ordinary build outputs
or touch existing Phase7D images. The result is a fresh 134,217,728-byte raw
GPT/FAT32 ESP image with `EFI/BOOT/BOOTX64.EFI`, kernel and initramfs, plus
`manifest.json` and a `.sha256` sidecar. The manifest hashes the exact source,
kernel, initramfs and image. It is a normal interactive build, with no
Phase7D/destructive/authorization diagnostic mode. Its linked map is checked
for destructive test and confirmation entry points. Existing backend write
callbacks and storage safety policy are preserved, not rewritten.

1. Verify the image SHA-256 against its sidecar with
   `Get-FileHash -Algorithm SHA256 -LiteralPath '.\build\physical-console-20261009-200452\seyrix-console-validation-x64-uefi.img'`
   from the Seyrix workspace. It must equal the SHA-256 above and the sidecar.
2. Use the machine's existing USB image-writing procedure to write only a
   separately identified disposable USB stick. This repository task has not
   written any physical device. Recheck the device identity yourself before
   using an image writer. Do not use any Phase7D destructive acceptance image.
3. Boot the stick using its **x64 UEFI** removable-media entry, with Secure
   Boot disabled if unsigned Limine requires it. Normal firmware configuration
   and normal kernel storage discovery remain in use. The test commands do
   not require a storage disk; disconnecting unrelated data drives is an
   optional way to keep the test environment minimal. Do not invoke storage,
   mount, formatting, disk rescanning or destructive commands during this test.
4. Photograph the normal welcome and `$ ` prompt. Type `echo physicalconsole`
   and confirm exactly one ordered output line, then `clear` and `help`.
5. Type `consolebench`. The worker generates deterministic text and then
   prints all seven results on screen. Record the resolution (columns/rows),
   `reserved_bytes`, `keyboard_dropped`, `tsc_hz_estimate`, and each case's
   `tsc`, `us_estimate`, framebuffer `bytes`, `reads`, `full`, `rows`, `cells`
   and `chars`. Photograph the complete result block. If the screen is small,
   use Page Up after it finishes to read earlier rows. Repeat three times
   under the same firmware resolution, CPU power settings, UART configuration
   and kernel/image. Use the median; preserve all three raw photographs.
6. Type `consolehistory`. It produces 2,100 numbered records (0..2099), each
   followed by a deterministic rotating alphabet. Long records wrap at the
   actual last column, without losing letters or inserting blank lines at an
   exact-width newline. Test Page Up/Down, Shift+Up/Down and Home. Type
   `echo reviewoutput` while reviewing: the output is recorded, but the view
   stays at its retained position. If that position is overwritten, it moves
   to the oldest remaining row. End returns to the current prompt and the
   recorded output. Navigation must never become part of a shell command.
7. Type `echo afterscroll` to confirm input still works. Backspace an edited
   input across a wrapped row and verify deletion. Test a tab-containing echo
   input and an exact-width line. Try both the available PS/2 and USB keyboard
   paths without changing layout configuration. Observe responsiveness while
   rerunning `consolebench`; it does not allocate or access disks in its
   output path.

Timing uses serialized TSC boundaries including a final framebuffer sfence.
`us_estimate` uses an approximately 40 ms calibration against the existing
PIT channel-0 counter. The timer owner only latches/reads its counter; it does
not change the divisor, mode, gate or IRQ routing. Sampling is bounded and
returns zero if unavailable. Calibration and frequency estimates can be
affected by preemption, firmware, virtualization or a non-invariant TSC:
retain raw ticks, and independently video/stopwatch the command from Enter to
the result prompt. Do not interpret delivered kernel ticks as wall time,
because render batches briefly mask local IRQs.

The first six cases exclude serial mirroring; sustained diagnostics use the
actual TTY and its serial mirror. An attached 115200-baud UART can dominate
that result. Prefer the reported no-COM1 physical-style configuration for
framebuffer comparison, and record UART presence. QEMU results demonstrate
the eliminated device reads and reduced traffic; they do not establish
physical UC performance. A visible speedup, correct output and responsive
scrollback on this image are physical acceptance evidence only after someone
performs these steps and supplies the measurements.

No physical acceptance result has been recorded. Phase7D identity comparison,
authorization predicates, scratch bounds and destructive images remain
unchanged; this is console stabilization, not a new development phase.
