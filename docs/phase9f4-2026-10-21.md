# Seyrix Phase 9F.4 — Physical Framebuffer Tearing & Presentation Improvements

**Date:** 2026-10-21
**Status:** Ready for manual physical-display verification; physical tearing is not declared fixed.

## Summary

The compositor completes bounded damage regions in private memory, then the kernel stages each submitted surface and writes its converted pixels directly into the active Limine linear framebuffer. No vertical-blank signal, scanout page switch, or documented framebuffer synchronization interface is available through this boot/display path. The last framebuffer copy can therefore overlap scanout and tear even when the compositor has already completed the region.

This phase preserves that simple presentation path and improves its damage batching and observability. Aero now combines horizontally adjacent 256×128 damage tiles into a single 512×128 composition and presentation, with input dispatched between each bounded region. It also reports exact bytes written by graphics presentations and bounded region timing, damage, and drag-latency metrics. QEMU verifies window placement and restoration, but cannot verify physical scanout or prove that tearing has been eliminated.

## 1. Pipeline and root-cause investigation

1. Aero receives app pixels over private IPC and stores them in per-client RAM. Initial and resized window snapshots are presented after the full requested pixel coverage is committed. Later client updates are incremental and add bounded regions to the compositor's damage map.
2. Window movement damages the old and new window bounds, expanded for the shadow. The compositor deduplicates damage tiles and shares a round-robin queue between window geometry, client content, and other damage sources.
3. Aero composes each region into private user-space memory. It dispatches graphics input between regions, so a large move or resize does not require one whole-window or whole-screen composition pass.
4. `GFX_PRESENT` copies the entire source surface into kernel staging before touching the framebuffer. The kernel clips to the screen, converts XRGB8888 to the boot framebuffer's format, and writes the resulting pixels to the single active linear framebuffer. This ordering protects the copy from later user changes; it does not synchronize those stores with scanout.
5. The Limine framebuffer information available to the kernel describes the framebuffer address, dimensions, pitch, bpp, and color masks. This path exposes no usable vblank wait, page selection, page flip, or documented display synchronization primitive. The implementation does not access undocumented GPU registers.

There is no framebuffer-sized compositor backbuffer and no synchronized frame swap. Private app/compositor buffers and kernel staging ensure complete input surfaces and composed regions, but cannot make the final write to the active scanout buffer atomic. Direct unsynchronized writes are the remaining physical tearing mechanism.

## 2. Changes and rationale

- Added `GFX_PRESENT_BYTES`, a lease-scoped counter of exact destination bytes written by successful presentation calls. It accounts for clipping and 16-, 24-, or 32-bit output conversion, saturates at `INT64_MAX`, and resets on graphics acquisition. It does not count console or other framebuffer writes.
- Added a 512×128 private damage surface backed by Aero's existing bounded frame allocation. If the next horizontal tile is also dirty, Aero composes and presents the two tiles together. Isolated tiles remain 256×128. This submits the same damage pixels with fewer kernel presentation calls and does not delay input until a full window is redrawn.
- Kept the existing damage map, queue order, client frame-commit rules, graphics lease model, and app isolation. No fixed refresh sleep, GPU path, SMP change, or unrelated kernel subsystem change was introduced.
- Added optional bounded `--perf` diagnostics for region composition/presentation duration distribution and maximum, timer resolution and TSC frequency, damage tiles/batches, exact framebuffer bytes, presentations and pixels during dragging, and input-event-to-presentation-copy-completion maximum. Hot paths update bounded counters/histograms rather than emitting per-region serial output.
- Extended graphics/framebuffer host tests for byte accounting, clipping, pixel formats, and lease acquisition reset. Counter saturation is enforced in the syscall but is not driven to `INT64_MAX` by the host fixture. Updated the Aero and native graphics API documentation with the new limits and unsynchronized-scanout caveat.
- Added `tests/phase9f4_drag_qemu.py`, a QMP drag test that checks final placement, unchanged window content, restored old desktop area, bounded batch size, metrics, and process/resource cleanup.

## 3. Before/after measurements

Startup/resize measurements below use QEMU TCG, BIOS, 128 MiB, one vCPU, and GTK. They are host-observed serial/QMP timings, not guest timestamps or panel scanout timings. The before values are the pre-change baseline; the after values are from the final Info build and verified resize rerun.

| Measurement | Before | After | Change |
|---|---:|---:|---:|
| Shell keyboard submit-to-prompt | 126.890 ms | 127.546 ms | +0.656 ms |
| Aero activation to ready | 199.188 ms | 205.495 ms | +6.307 ms |
| Aero activation to first visible window | 416.446 ms | 421.623 ms | +5.177 ms |
| Aero activation to complete window | 471.414 ms | 478.460 ms | +7.046 ms |
| QEMU CPU seconds through complete window | 0.4531 s | 0.4375 s | −0.0156 s |

These are single-run comparison points with serial and screenshot polling overhead. They show no large startup regression in this run, but are not a repeated benchmark or a physical responsiveness measurement.

The final QEMU drag run recorded 59 drag-damage presentations covering 3,407,872 logical region pixels and 45,421,728 total graphics-presentation framebuffer bytes for the compositor lease. It composed 242 damage tiles in 145 batches, with a maximum of two tiles per batch. The recorded maximum input-event-to-presentation-copy-completion interval was 50,000,750 ns. QEMU's guest timer resolution for these region measurements was about 10,000,150 ns and TSC frequency was zero, so p50/p95 timing values are intentionally reported as unavailable (`-1`). The 180,002,700 ns region maximum is timer-coarse and must not be interpreted as panel presentation latency or a typical per-region cost.

## 4. Regression and correctness results

| Verification | Result | Evidence |
|---|---|---|
| Phase 9F.4 drag/restoration stress | PASS | `build/verification/phase9f4-drag-final2/drag-tcg-result.json`; BIOS, TCG, 128 MiB, one vCPU, no physical disks. Final window position matched (600,360); static upper-window pixels matched 100%; the lower interactive list region differed in 13,112 pixels; the old area had zero differing pixels outside the tested shadow margins. No queue drops; graphics, IPC, render memory, and compositor cleanup passed. |
| Phase 9F.2 startup, coherent first frame, keyboard, and 3 resize orientations | PASS on 90-second transaction timeout rerun | `build/verification/phase9f4-after-verified/launch-tcg-timing.json`; `initialFrameAtomic=true`, zero pixels changed between first-visible and complete screenshots, resize commits for 592×320, 624×320, and 624×344, and keyboard input changed the field during resize. An earlier run with a 60-second resize timeout expired; the verified rerun completed cleanly. |
| Phase 9F.1 QMP USB mouse correction | PASS in Trace build | `tests/phase9f1_mouse_qemu.py`; the Info-profile attempt did not include the USB Trace records that this diagnostic test requires, so it was rerun with Trace enabled. The final canonical image was rebuilt at Info afterward. |
| Phase 9E host lifecycle/UI tests | PASS | `tests/Phase9EHost.ps1`; covers framework lifecycle, widget ownership, pointer capture, edit behavior, allocation failure, and cleanup. |
| BIOS/UEFI QEMU desktop matrix | PASS, all four | `build/verification/phase9f4-matrix/bios-64-shell-result.json`, `build/verification/phase9f4-matrix/bios-128-shell-result.json`, `build/verification/phase9f4-matrix/bios-256-shell-result.json`, and `build/verification/phase9f4-matrix/uefi-128-shell-result.json`; each reports `physicalDisksAttached=false`. The suite covers shell/Aero lifecycle, launches, drag, resize, fullscreen, UI input, crash isolation, and recovery. |
| `tests/Phase9E.ps1` wrapper | FAIL before its QEMU matrix | The Phase 9A host fixture process exited `-1073741819` in `aero_host_resize_frame_transaction_run` on Windows. The same wrapper failure occurred with both available Python launch paths. The standalone Phase 9E host suite and the direct Phase 9F.2 QEMU resize run passed; the wrapper failure remains a test-harness issue to investigate separately. |
| Hardening native-host suite | PARTIAL on Windows | Available host checks passed except `HardeningHost`, which reports that its native executable fixtures currently require a POSIX host. `tests/Hardening.ps1` results are in `build/verification/kernel-hardening-20261021-233421/results.json`. |
| `git diff --check` and drag-test Python syntax | PASS | No whitespace errors; test script compiles. |

The drag test's screenshots and result file are under `build/verification/phase9f4-drag-final2/`. Its `windowStaticPixelMatchRatio=1.0` covers the unchanged upper 184 pixels of the window. It separately reports the dynamic lower scroll-list area, rather than treating intentional UI animation as stale content.

## 5. Build details

- Build command/profile: `scripts/Build-Phase9A.ps1 -LogLevel Info`.
- Canonical ISO: `build/seyrix.iso`.
- ISO SHA-256: `98b4a4242573ee71a4affadcae4702b876e62a4032d85bcc029d75351f8c275e`.
- Build identity: `ed7b2f580be3fc6819a1e8775be7cd42a62dd0215e4feba2234971501400b04d`.
- Source revision: `6bb27259aab17045eb68fe507608db47d3a0a439`.
- Source fingerprint: `5540beeac7fcdbea15b9b6b9b2052cd990bb0ed29977458cb98ff002e711fe5e`.
- The build validated BIOS and UEFI El Torito entries. The four direct QEMU desktop runs used this canonical Info image.
- No separate physical USB image was generated. No physical drive was flashed, written, or modified.

## 6. Limitations and remaining issues

- The implementation reduces presentation-call overhead for adjacent dirty tiles and verifies software composition/restoration. It does not establish a tear-free scanout path and may still show horizontal tearing on real hardware.
- QEMU TCG does not provide a useful TSC frequency for the region histogram, and the guest timer resolution is too coarse for meaningful per-region p50/p95. The reported drag-to-copy maximum ends after the kernel's unsynchronized framebuffer write; it is not the time at which the display panel scans those pixels.
- The Phase 9E wrapper's Windows host-fixture crash and the POSIX-only hardening fixture remain outstanding verification limitations. Focused Aero host and QEMU checks described above pass.

## 7. Manual physical hardware verification

Use the already available boot medium and the intended UEFI hardware configuration. This work did not modify or flash a drive.

1. Record the monitor/panel model, connection, firmware display mode, resolution, and refresh rate. Boot the Info build and confirm the same resolution and Aero appearance as the prior physical test.
2. Launch the same Aero client window used for the previous tearing observation. Move it rapidly across the desktop with repeated horizontal sweeps, diagonal sweeps, and direction reversals while holding the mouse button. Observe whether horizontal discontinuities remain, their location, and whether they persist across the full motion.
3. Repeat over both static desktop content and other windows. Check that the old window area is restored, the new position is correct, and no stale window trails remain. Test pointer movement and buttons, then perform horizontal, vertical, and diagonal resize operations.
4. Verify keyboard and shell response while Aero is active, and confirm the Phase 9F.1 pointer direction and Phase 9F.2 resize behavior remain correct.
5. If collecting `--perf` output, retain the complete `AERO_PERF_SUMMARY` and note that its timings stop at software copy completion. Compare runs at the same resolution, refresh rate, firmware mode, workload, and monitor; do not treat a camera rolling-shutter band as proof of display tearing.
6. Report whether tearing is visible, whether it changed during drag, and the tested display mode. Do not mark the physical tearing issue resolved until this test is performed and its result is confirmed.
