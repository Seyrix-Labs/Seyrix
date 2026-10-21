# Seyrix Phase 9F.1 — Mouse Input Investigation & Repair

**Status: AUTOMATED PASS; PHYSICAL MOUSE ACCEPTANCE PENDING.** Phase 9F is not
fully accepted until the manual WHPX checks below pass.

Date: 2026-10-21.

## Root cause

The defect is in the pre-Phase 9F QEMU SDL display configuration, not in the
Seyrix HID decoder or Aero cursor path. The interactive launcher used
`-display sdl` with a resizable window. QEMU's SDL `handle_mousemotion` scales
host-relative X and Y independently using display-surface width and
guest-surface width for X, and corresponding heights for Y. A host window
whose effective X and Y scales differ can therefore give physical relative
movement different framebuffer deltas on the two axes. See QEMU's
[SDL input handler](https://github.com/qemu/qemu/blob/master/ui/sdl2.c#L467-L496).

The source history confirms the Seyrix path predates Phase 9F: the boot mouse
report parser and independent kernel X/Y movement and clamping are from
2026-10-12; the Aero compositor consumes the kernel's absolute framebuffer
coordinates directly. Phase 9F added wheel routing and initial-frame/rendering
work, but did not change relative X/Y decoding or scaling. The SDL launcher was
already present before the Phase 9F commit. This is a pre-existing host
frontend scaling issue, not a Phase 9F rendering regression.

The USB boot mouse report uses byte 1 as signed X and byte 2 as signed Y.
`hid_mouse_report_ex()` in `kernel/drivers/usb/hid_keyboard.c` casts both
report bytes to `int8_t`; `xhci_report_event()` in
`kernel/drivers/usb/xhci_device.c` passes both values to
`graphics_mouse_wheel()`. The kernel adds each delta to its corresponding
framebuffer coordinate, clamps against that axis's framebuffer boundary, and
queues `GFX_MOVE`. `route_mouse()` in `userland/apps/aerocomp/main.c` uses the
received absolute X/Y values directly.
There was no Y multiplier, different normalization, incorrect report offset,
or axis-specific compositor behavior. The QMP measurements below also show no
Y event loss or overflow in this pipeline.

The repair changes `Run-Aero.ps1` to QEMU GTK with `zoom-to-fit=on` and
`keep-aspect-ratio=on`, so both guest axes share a uniform display scale. QEMU
documents these GTK display options in its
[system invocation reference](https://www.qemu.org/docs/master/system/qemu-manpage.html).
The xHCI controller and relative `usb-mouse` device remain unchanged. No
arbitrary sensitivity multiplier or mouse API change was added.

## Instrumentation

Trace builds log at most 32 non-idle mouse reports at each stage. The xHCI log
includes raw X/Y bytes and their signed values; the kernel log includes X/Y
deltas and the clamped cursor position; `aerocomp --mouse-diag` logs received
deltas, event coordinates, and final compositor cursor coordinates. Normal
Info builds do not emit these logs. Build and run the optional trace path with:

```powershell
.\scripts\Build-Phase9A.ps1 -LogLevel Trace
.\scripts\Run-Aero.ps1 -Accel whpx
```

At the Seyrix shell, run `aerocomp --mouse-diag` and inspect the serial output.

## Before and after measurements

The pre-change QMP baseline injected relative reports directly through QEMU's
USB mouse, bypassing the SDL host-window transform. It showed the Seyrix
pipeline itself was 1:1 before the repair. Afterward, the bounded HID, kernel,
and compositor traces agreed with framebuffer screenshots under both TCG and
WHPX.

| Path/input | Before | After (TCG and WHPX) |
| --- | ---: | ---: |
| Physical mouse with old SDL launcher | Y reported as severely under-responsive; no sampled distance ratio | Pending manual measurement |
| QMP X `+32`, Y `0` | Cursor X `+32`, Y `0` | Cursor X `+32`, Y `0` |
| QMP X `0`, Y `+32` | Cursor X `0`, Y `+32` | Cursor X `0`, Y `+32` |
| QMP Y `+1` then `-1` | 1 pixel each way | 1 pixel each way |
| QMP diagonal `(+24,+24)` | Cursor X `+24`, Y `+24` | Cursor X `+24`, Y `+24` |
| QMP `(+127,+127)` then `(-128,-128)` | Independent signed-axis movement | `(+127,+127)` then `(-128,-128)` |
| QMP beyond bottom-right / top-left | Clamped to framebuffer edge | Clamped at `(1279,799)` / `(0,0)` |

For the post-change `+1 Y` report, all stages agreed: raw `(00,01)`, signed
`(+0,+1)`, kernel event `(dx=0,dy=+1)` with cursor `(640,401)`, compositor
delta `(0,1)`, final cursor `(640,401)`. The negative report likewise remained
`-1` through the kernel and returned the cursor to `(640,400)`. Results and
screenshots are in `build/verification/phase9f1-mouse/`.

These are QMP/guest measurements, not physical mouse sensitivity measurements.
The original physical symptom was qualitative; no numeric pre-change physical
ratio is available. Manual validation of the GTK frontend remains outstanding.

## Files changed

- `scripts/Run-Aero.ps1` — use aspect-locked GTK display scaling.
- `scripts/Build-Phase9A.ps1` — optional validated `-LogLevel` for Trace builds.
- `kernel/drivers/usb/xhci_device.c` — bounded raw and signed HID diagnostics.
- `kernel/drivers/graphics.c` — bounded kernel delta and final-coordinate logs.
- `userland/apps/aerocomp/main.c` — optional compositor input diagnostics.
- `tests/graphics_host.c` — signed axis, small movement, diagonal, wheel, and malformed-report assertions.
- `tests/xhci_topology_host.c` — production xHCI small Y and diagonal report assertions.
- `tests/phase9f1_mouse_qemu.py` — BIOS QMP movement, signed-range, screenshot, and boundary regression.
- `docs/aero-compositor.md` — pointer-scaling and trace-use notes.
- `docs/latest-2026-10-21-phase9f1.md` — this active report.
- `docs/latest-2026-10-21-phase9f.md` — replaced as the active report; its contents remain in committed Git history.

## Tests and verification

- `python -m py_compile tests\phase9f1_mouse_qemu.py` — PASS.
- `scripts/Build-Phase9A.ps1 -LogLevel Trace` — PASS.
- QEMU 11.0.50 accepted the configured GTK `zoom-to-fit` and `keep-aspect-ratio` options — PASS; the temporary validation VM was stopped and checked for exit.
- `tests/Phase9E.ps1 -HostOnly` — PASS; includes graphics/HID parsing, xHCI transport, Aero mouse drag/resize, scroll-view wheel input, and cleanup tests.
- `tests/Phase9E.ps1` — PASS: BIOS 64, 128, and 256 MiB; UEFI 128 MiB. Existing QMP coverage exercised buttons, window dragging and resizing, application lifecycle, scrolling, text input, and multiple windows.
- `tests/phase9f1_mouse_qemu.py` — PASS with BIOS 128 MiB under TCG and WHPX. Positive/negative X and Y, one-pixel vertical motion, diagonal motion, signed boundary deltas, framebuffer clamps, and stage-by-stage trace values matched. QEMU was terminated and checked for exit by the harness.
- The Phase 9E matrix reported zero graphics queue drops, all eight created processes terminated and reaped, zero final process slots, and zero kernel invariant failures in each BIOS/UEFI configuration. Host allocation-failure and cleanup tests passed. These checks cover the tested workloads; they do not establish a general long-duration leak-free guarantee.

| Boot configuration | PMM frames before = after | Processes created / terminated / reaped | Open handles at exit | Graphics queue drops | Invariant failures |
| --- | ---: | ---: | ---: | ---: | ---: |
| BIOS 64 MiB | 14,328 | 8 / 8 / 8 | 0 | 0 | 0 |
| BIOS 128 MiB | 30,679 | 8 / 8 / 8 | 0 | 0 | 0 |
| BIOS 256 MiB | 63,381 | 8 / 8 / 8 | 0 | 0 | 0 |
| UEFI 128 MiB | 18,670 | 8 / 8 / 8 | 0 | 0 | 0 |

## Remaining limitations

- Physical movement through Windows pointer capture and the GTK display has
  not been manually measured. The QMP tests cannot validate that host path.
- The original physical symptom has no sampled distance ratio for a numeric
  before/after comparison.
- Trace diagnostics are capped at 32 reports per stage, and the new QMP
  sequence is not a long-duration input stress test.
- GTK options were validated with QEMU 11.0.50; other QEMU builds must include
  the GTK backend.
- No physical disk was attached or written.

## Manual acceptance steps

Run `.\scripts\Run-Aero.ps1 -Accel whpx` and enter `aerocomp` at the Seyrix
shell. Test with the cursor away from screen edges so clamping does not affect
the result:

1. Sweep horizontally, then vertically across the desktop. Compare distance
   in both directions and confirm normal movement throughout the desktop.
2. Make several small vertical movements in both directions. Confirm each
   produces a visible, smooth cursor change.
3. Move diagonally in all four diagonal directions and check that both axes
   advance together.
4. Open Aero UI Demo. Drag its title bar horizontally, vertically, and
   diagonally; release and click controls to verify buttons still work.
5. Resize using the top, bottom, left, and right edges, then all four corners.
   Confirm resizing responds along both axes in every direction.
6. Scroll the demo's scroll view with the wheel, click list items and buttons,
   and verify text-field interaction.
7. Open multiple windows, move them, bring each to the front, and repeat drag,
   resize, click, and scroll interactions.

For stage diagnostics, build with `-LogLevel Trace`, launch the VM, and enter
`aerocomp --mouse-diag`; confirm signed HID values, kernel deltas, compositor
deltas, and final coordinates agree. Record the result before accepting Phase
9F.
