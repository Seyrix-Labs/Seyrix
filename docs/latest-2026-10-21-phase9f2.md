# Seyrix Phase 9F.2 — System-Wide Performance Recovery & Coherent Resize Rendering

**Status: AUTOMATED PASS; MANUAL VERIFICATION PENDING.** The implementation and
the requested QEMU regression matrix pass. Final interactive acceptance still
requires the user to exercise the Windows host input path and resizing behavior.

Date: 2026-10-21.

Implementation commit: `64fc76a` (`gui: restore responsiveness and commit coherent resize frames`).

## 1. Executive summary

The system-wide lag came from trace diagnostics in the Phase 9F.1 diagnostic
image. xHCI event traces and keyboard HID report traces were written through
the serial port from the xHCI event/interrupt path. Serial transmission busy
waits for the UART, so the diagnostic build could hold up the guest even at
the shell prompt. The normal Info build suppresses those traces. Trace output
is now bounded to 32 xHCI events and 32 changed, active keyboard reports per
boot; mouse tracing remains bounded. USB polling, report decoding, interrupt
handling, and the corrected X/Y path were not changed.

Resize rendering now uses generation-tagged frame transactions. The
compositor leaves the last committed client image visible while it stages the
new frame, checks complete pixel coverage, and promotes the complete image
with one full-window presentation. The initial-frame barrier and bounded IPC
batching/compressed pixel spans remain in place. A full-window resize surface
is composed in the existing software renderer; there is no GPU dependency.

The F1 active report is preserved in commit `43087e1` and has been removed
from the working tree now that this report is active.

## 2. Global performance regression: root cause

Phase 9F.1's mouse investigation used a Trace-level kernel image. The normal
launcher runs the image already built at `build/seyrix.iso`; it does not
rebuild it. In that Trace image, `drain_events()` in
`kernel/drivers/usb/xhci.c` emitted a trace line for every drained xHCI event.
The interrupt callback drains events and calls `xhci_report_event()`, where
the keyboard path also logged every HID report, including idle reports. Those
calls ran synchronously while handling input. `log_trace()` writes through
`arch_serial_write()`, and the x86 serial driver spins until the UART is ready
for each character. With `Run-Aero.ps1` using `-serial stdio`, the diagnostic
output therefore added serial busy-wait work directly to the guest's input
interrupt path. This explains why typing was delayed before Aero started; it
was not a compositor-only rendering problem.

The evidence does not indicate a USB polling storm or an introduced busy
poll: the trace USB run counted 960 xHCI IRQs, 938 HID reports, zero polled
events, zero USB errors, and zero unexpected events. The boot mouse report
interval samples were approximately 100.0 ms and 120.0 ms. The actual mouse
and keyboard event processing was retained; the correction bounds only the
expensive diagnostic output. Normal Info builds emit no per-report Trace
lines.

Under the same short input sequence, the pre-fix Trace serial logs contained
44 keyboard-report lines and 108 xHCI-event lines for both TCG and WHPX. The
corrected Trace build produced 22 active/changed keyboard-report lines and
stopped xHCI event logging at its 32-line cap under both accelerators. This
does not mean that interrupt counts were reduced: it shows that diagnostic
serial traffic is capped.

## 3. Resize partial-frame regression: root cause

Before this change, the `AERO_MESSAGE_RESIZE_ACK` path applied the new
`pixel_width` and `pixel_height` immediately and cleared the visible client
buffer. Each following `AERO_MESSAGE_PIXELS` or `AERO_MESSAGE_PIXEL_RUNS`
message wrote directly into that visible buffer and queued client damage.
`receive_client()` then scheduled those damage tiles for presentation as they
arrived. The initial-frame `READY` barrier prevented this during the first
window display, but no matching completion barrier existed for a resized
frame. Consequently, the compositor could present early top rows before the
lower pixel spans had arrived.

The relevant path is `handle_client_message()` in
`userland/apps/aerocomp/main.c`, which previously called
`aero_apply_resize_ack()` and then queued damage; pixel messages went directly
through `aero_apply_pixel_message()` and `queue_client_span_damage()`. The
initial-frame-only presentation path used `present_initial_frame()` and did
not cover subsequent resize generations.

## 4. Resize transaction and safety behavior

Repository clients that advertise `AERO_CAP_RESIZE_FRAME` now use the resize
serial as a frame generation. The existing 16-byte pixel header ABI is
preserved; its two former reserved halfwords carry the generation. A client
sends `RESIZE_ACK`, all replacement pixel spans, and then
`RESIZE_FRAME_READY` with the matching serial and dimensions.

Before sending the resize request, the compositor allocates a staging buffer
bounded by the supported maximum client size (640 × 360 × 4 = 921,600 bytes
per resizing client). It does not change the committed client dimensions or
pixels when the ACK arrives. Pixel messages for the active generation are
validated and written to staging. A coverage bitmap counts each pixel once,
so duplicate spans do not make an incomplete frame appear complete. The
compositor rejects malformed or future generations, ignores stale pixel
generations, and accepts completion only for the active serial, dimensions,
and fully covered frame. An exact duplicate completion is idempotent.

On commit, the complete stage is copied into the committed client buffer and
released. `present_resize_frame()` composes the full visible window bounds,
desktop, shell, other windows, and cursor into the existing bounded frame
buffer and calls `gfx_present()` once. Incoming staged spans do not enqueue
visible client damage. While a transaction is pending, the previous committed
image remains available and is clipped/scaled by the existing compositor as
the outer window geometry changes.

If compositor staging allocation fails, the resize is canceled before the
client ACK and the old geometry/frame is repainted. A client allocation
failure sends `RESIZE_REJECT`; the old frame remains. A client that exits
during assembly releases its stage in disconnect cleanup. Rapid drag changes
while a transaction is active update the requested geometry; once the active
generation commits, the compositor can issue the next serial. Every shipped
resizable client advertises the transaction capability. Clients that omit
that capability retain the prior compatibility path and therefore do not get
the new atomic-resize guarantee.

A full-frame resize currently transfers one pixel coverage bitmap scan and
copies the staged pixels into the committed buffer at promotion. This bounded
copy is accepted to retain the last valid frame on allocation failure and to
keep process/client buffers isolated. No extra per-generation buffers are
retained after commit or disconnect.

## 5. Input and performance comparison

The Phase 9F baseline reports WHPX first/stable complete-window observations
of 145.016/204.424 ms and TCG observations of 419.155/477.130 ms. The final
Phase 9F.2 QMP launch test measured:

| Metric | TCG Phase 9F | TCG Phase 9F.2 | WHPX Phase 9F | WHPX Phase 9F.2 |
| --- | ---: | ---: | ---: | ---: |
| First complete/visible window | 419.155 ms | 434.423 ms | 145.016 ms | 147.813 ms |
| Stable complete window | 477.130 ms | 496.024 ms | 204.424 ms | 206.996 ms |
| Shell Enter-to-next-prompt observed before Aero | Not measured | 125.508 ms | Not measured | 137.614 ms |
| Initial frame result | Coherent | Atomic; 0 changed pixels between first-visible and stable screenshots | Coherent | Atomic; 0 changed pixels between first-visible and stable screenshots |

The final QMP observations are about 15–19 ms higher on TCG and 3 ms higher
on WHPX. These are host-observed QMP/serial/screenshot bounds, not guest
timestamps or physical scanout times; the variance is small relative to
run-to-run polling and screenshot timing.
The 580 initial pixel messages, 73 receive batches, 230,400 client pixels,
and one presentation were observed under both accelerators.

The shell test typed `helpx`, used Backspace, and submitted `help` while the
compositor was not running. The reported time is from the host's QMP Enter
request to the next serial-observed prompt; it is not per-key latency. No
reliable guest per-key or per-mouse-event latency value was available. The
performance runs used the PIT fallback with 10 ms timing resolution, and
their latency percentiles were unavailable (`TSC_HZ=0`, percentile fields
`-1`). The final interaction workload reported queue peak 2, zero input queue
drops, and IPC batches no larger than 8 under both accelerators. Its coarsely
sampled maximum event ages were 370 ms under TCG and 70 ms under WHPX; these
are queue-age proxies with PIT fallback timing, not precise key or mouse
delivery latencies. The USB keyboard test reported zero dropped keyboard
events. The same stress runs measured maximum damage-tile times of 190 ms
under TCG and 30 ms under WHPX, with maximum renderer samples of 90 ms and
20 ms respectively. These are compositor-workload maxima; there is no saved
Phase 9F event-age/render-time series for a direct before/after comparison.

The QMP mouse regression covered ±1 Y, ±32 X/Y, diagonals, signed large
deltas, and framebuffer-edge clamping. Both TCG and WHPX screenshots and
Trace values confirmed the requested signed X/Y deltas and resulting cursor
positions. The final launch test interleaved keyboard input with pointer
movement during diagonal resizing and confirmed the focused text-field image
changed.

Resize telemetry from the final TCG and WHPX runs:

| Final resize | Client pixel messages | Client pixels | Full surface pixels presented | Presentations |
| --- | ---: | ---: | ---: | ---: |
| 592 × 320 diagonal | 523 | 189,440 | 216,128 | 1 |
| 624 × 320 horizontal | 523 | 199,680 | 227,392 | 1 |
| 624 × 344 vertical | 555 | 214,656 | 242,896 | 1 |

Intermediate generations created by pointer movement were also committed
separately and each had one presentation. The integration harness verified
the matching generation, complete pixel count, and single presentation. The
host model test verifies that the old image stays visible until full coverage,
then changes atomically.

The final-source performance workload additionally exercised movement, drag,
resize, appearance changes, three windows, and closes. It counted 7,287 pixel
messages and 5,646 presentations under TCG; 8,490 pixel messages and 7,970
presentations under WHPX. Those totals include the whole interaction workload,
not a single resize. The resize transaction itself used 523–555 pixel messages
per final generation. No reduction to bounded IPC batches or compressed pixel
spans was made.

## 6. BIOS/UEFI regression matrix and resource cleanup

`tests/Phase9E.ps1` passed on the final source and rebuilt the canonical
`build/seyrix.iso` at the normal Info log level. The matrix reported:

| Boot configuration | PMM frames before = after | Processes created / terminated / reaped | Open handles at exit | Process slots at exit | Intentional user faults contained | Invariant failures |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| BIOS 64 MiB | 14,327 | 8 / 8 / 8 | 0 | 0 | 1 | 0 |
| BIOS 128 MiB | 30,678 | 8 / 8 / 8 | 0 | 0 | 1 | 0 |
| BIOS 256 MiB | 63,380 | 8 / 8 / 8 | 0 | 0 | 1 | 0 |
| UEFI 128 MiB | 18,669 | 8 / 8 / 8 | 0 | 0 | 1 | 0 |

The Phase 9E host and QEMU workloads also passed UI allocation-failure,
widget lifecycle, process crash isolation/recovery, window close, and normal
cleanup checks. `aero_host_resize_frame_transaction_run` covers out-of-order
and duplicate spans, missing coverage, duplicate completion, stale generation
rejection, resize cancellation, and remove/recreate during a pending frame.
The UI host suite injects client replacement-buffer allocation failure and
checks for a resize rejection without an ACK. The compositor's staging
allocation-failure branch is covered at the core/model cancellation boundary;
there is no end-to-end forced allocator failure inside the running compositor.

The separate Trace USB test reported 960 xHCI IRQs, 938 HID reports, zero
polled events, zero USB errors, zero keyboard drops, restored PMM baseline,
zero open handles, zero process slots, and zero invariant failures. The
compositor performance runs restored PMM and had zero handles/process slots
at exit. The maximum active compositor staging allocation is bounded to
921,600 bytes per supported resize client; the demo's reported per-process
dynamic memory peak during resizing was 1,835,008 bytes.

## 7. WHPX/TCG command and limitations

Both accelerators were selected explicitly in QEMU with `-accel whpx` or
`-accel tcg`; there is no silent fallback. WHPX logs contained
`Failed to get performance monitoring features, hr=80370300` and
`Ignoring request for interrupt vector 0`. QEMU continued with WHPX selected;
the launch results do not report a TCG fallback. The output was headless QMP
with xHCI, USB keyboard, and USB mouse devices; no physical disk was attached.

`Run-Aero.ps1 -Accel whpx` prints the resolved QEMU command and
`QEMU accelerator: whpx`; its launch arguments include
`-machine q35,i8042=off -accel whpx -m 128M -smp 1 -cdrom build/seyrix.iso
-boot order=d -display gtk,zoom-to-fit=on,keep-aspect-ratio=on -serial stdio
-monitor none -no-reboot -no-shutdown`, followed by the xHCI controller,
`usb-kbd`, and `usb-mouse`. The QMP runs used the same explicit accelerator
selection with `-display none`, serial-file capture, and a localhost QMP
socket so screenshots and input events could be sampled headlessly.

Host CPU percentage, exact per-key guest latency, and a long-duration resize
soak were not measured. The automated pointer tests inject QMP relative USB
events; they do not measure Windows pointer capture or physical mouse
sensitivity. The existing GTK host-display path and manual Windows interaction
still need acceptance. The old report's GTK axis-scaling finding remains the
explanation for the mouse movement correction; this phase preserved that fix.

## 8. Tests and evidence

- `tests/Phase9E.ps1` — PASS on final source; host suites plus BIOS 64/128/256
  MiB and UEFI 128 MiB. Summary: `build/verification/phase9e/runner-summary.json`.
- `tests/phase9f_launch.py` — PASS on the final Info ISO under TCG and WHPX;
  shell input, initial coherent frame, resize generations, keyboard during
  resize. Evidence: `build/verification/phase9f2/final-tcg/` and
  `build/verification/phase9f2/final-whpx/`.
- `tests/phase9e1_perf.py` — PASS on the final Info ISO under TCG and WHPX;
  multi-window movement, resize, appearance and cleanup workload. Evidence:
  `build/verification/phase9f2/final-perf-tcg/` and
  `build/verification/phase9f2/final-perf-whpx/`.
- `tests/phase9f1_mouse_qemu.py` — PASS under TCG and WHPX using a Trace build;
  signed movement and screenshot checks. Evidence:
  `build/verification/phase9f2/mouse-trace-tcg/` and
  `build/verification/phase9f2/mouse-trace-whpx/`.
- `tests/Phase9AHost.ps1 -EvidenceName phase9a-9f2g` and
  `tests/Phase9EHost.ps1` — PASS; resize-frame model and UI lifecycle tests.
- `tests/UsbKeyboard.ps1 -Mouse -ExpectedLogLevel Trace -EvidenceSuffix phase9f2`
  — PASS; bounded Trace output and xHCI/HID counters.
- `python -m py_compile tests/phase9f_launch.py tests/phase9f1_mouse_qemu.py tests/phase9a_host.py`
  — PASS.
- `git diff --check` — PASS.

## 9. Manual verification instructions

**Manual verification pending.** Build or use the normal Info image, then run:

```powershell
.\scripts\Build-Phase9A.ps1
.\scripts\Run-Aero.ps1 -Accel whpx
```

At the Seyrix shell, type quickly, hold Backspace, and enter several commands
before launching Aero with `aerocomp`. Check that input appears without a
noticeable delay. In Aero, test small and large horizontal/vertical motion,
diagonal movement, clicks, wheel scrolling, dragging, and resizing. Open Aero
UI Demo repeatedly and confirm its initial frame appears together. Resize it
horizontally, vertically, and diagonally, slowly and rapidly, then repeat the
resizes. Confirm there is no top-to-bottom redraw, partial/corrupt frame,
freeze, or noticeable keyboard/mouse slowdown. Open multiple Aero apps, check
stacking and movement, then close them and confirm cleanup.

Do not mark Phase 9F.2 accepted until those manual behaviors are confirmed.
