# Seyrix Phase 9E.1 — Aero Performance & Responsiveness

**Status: AUTOMATED PASS; MANUAL RESPONSIVENESS PENDING.** The compositor's measured synchronous input redraw fell by about 98–99.9% in the tested window movement and resize routes. The automated BIOS/UEFI and accelerator checks pass. Their clock is too coarse to establish pointer latency, and the requested final subjective check remains for the user.

## Scope and diagnosis

The work investigated the Phase 9E pointer lag while preserving the C kernel, C syscall ABI, C compositor, freestanding C++ Aero UI, Ring 3 application isolation, protocol v1, and copied IPC pixel transport. No kernel graphics API, shared framebuffer, GPU path, or physical disk was added or used. Phase 9F and Orbit were not started.

The measured bottlenecks were in synchronous redraw work on the compositor's input and client-message paths:

- A pointer move synchronously recomposed 128×64 desktop tiles around old and new cursor positions. The cursor was also included in regular tile composition. With windows open, one mouse event could therefore present tens of thousands of pixels.
- Drag and resize repainted old and new window regions separately while the pointer was moving. Resizing a large application could fan out into hundreds of tile presentations per event.
- Client `PIXELS` updates were converted into immediate window redraws after each IPC batch. Resize acknowledgements, window creation/closure, and focus transitions also contained synchronous full-window redraws. A stress run first exposed a 440 ms maximum client-message batch; queuing these transitions reduced the final observed maximum to about 40 ms on TCG.
- Opaque client pixels went through the generic clipping and alpha-blending path. The compositor did not have a cheap bounded writer for already-opaque client content.
- The app registry had three clients, but the graphics/IPC wait set accepted only two handles. The three-window stacking order also was not maintained as a full permutation. Both issues had production-path tests added and were corrected while exercising multiple windows.

## Changes

- Cursor motion restores the old 12×14 region and draws the new cursor through a dedicated 12×14 surface. Regular 128×64 tile composition paints the cursor once.
- Old/new drag and resize bounds are unioned with widened arithmetic and queued into a fixed, deduplicated screen-tile map. Client pixel spans are mapped to bounded per-client tile maps. A round-robin services client and geometry damage, composing one tile between input drains.
- The event loop drains at most four graphics events per pass and receives at most eight IPC messages per connected client. While damage is pending, it services clients nonblocking and keeps draining input. The three-handle wait set remains compatible with existing two-handle callers; the kernel reads only the counted handles.
- Client creation, title, close, resize-ack, and focus repaint work is queued instead of synchronously redrawing whole windows in IPC handlers.
- Client content uses a bounded direct opaque pixel writer. Rounded frames, shadows, clipping, alpha-composited decorations, shell appearance, and the existing tile renderer remain in place.
- Three-window stacking is maintained as a complete permutation. `scripts/Run-Aero.ps1` still defaults to TCG and accepts `-Accel whpx` for an optional Windows WHPX run; the xHCI keyboard and mouse configuration is unchanged.

## Baseline and optimized measurements

Baseline and optimized runs used the same 1280×800 BIOS, q35, one-vCPU, 128 MiB QEMU configuration per accelerator, with xHCI input and no physical disks. The table reports pixels synchronously presented inside each input handler, divided by input events in the two-visible-window Light Mode route. The optimized compositor processes accumulated window damage later in bounded tiles; those queued presentations are counted separately and are not included in this input-path comparison.

| Accelerator | Route | Baseline events / pixels per event | Optimized events / pixels per event | Reduction |
| --- | --- | ---: | ---: | ---: |
| TCG | Desktop movement | 68 / 24,937 | 227 / 504 | 98.0% |
| TCG | Window movement | 159 / 22,979 | 341 / 504 | 97.8% |
| TCG | Window resize | 2 / 675,840 | 30 / 504 | 99.93% |
| WHPX | Desktop movement | 113 / 28,056 | 240 / 504 | 98.2% |
| WHPX | Window movement | 390 / 24,702 | 349 / 504 | 98.0% |
| WHPX | Window resize | 4 / 665,600 | 41 / 504 | 99.92% |

The scripted workloads generate different event counts between runs, so the per-event comparison is more useful than total pixels. The 504-pixel input path corresponds to restoring the prior cursor image, restoring the new cursor background, and overlaying the cursor. The window's actual movement, resize, and client updates continue through the queued tile compositor. A three-window movement scenario was also exercised in the optimized run.

The performance harness kept input arriving during pending client pixel damage: it recorded 826 such mouse events on TCG and 756 on WHPX. Maximum graphics queue depth was 2, with zero dropped events. IPC batch size was capped at 8 per channel. Maximum measured batch duration was 40,000,600 ns on TCG and 30,000,450 ns on WHPX; maximum damage-tile duration was 50,000,750 ns and 10,000,150 ns, respectively.

Timing is a material limitation: invariant TSC was unavailable (`TSC_HZ=0`), the fallback clock period was about 10,000,150 ns, and latency percentile fields returned unavailable (`-1`). The diagnostic's maximum input-event age was 290,004,350 ns on TCG and 110,001,650 ns on WHPX in these injected runs. These coarse maxima do not provide reliable frame or end-to-end pointer-latency measurements. No FPS or precise latency claim is made. The TCG tile-time and event-age maxima also leave room for improvement under synthetic load.

## Regression coverage and results

Commands run:

```powershell
.\scripts\Build-Phase9A.ps1
.\tests\Phase9E.ps1
```

The full Phase 9E runner passed its Phase 9B/9D host suites, Aero core and framework host tests, image build, and QEMU matrix. Added production-path assertions cover three-window wait readiness and focus/stack uniqueness, two-handle wait-set compatibility, invalid wait sets, overflow-safe damage union, cursor-region composition equivalence, and cleanup. The performance harness also checks bounded IPC batches, mouse events during client damage, no dropped input, and exact process/IPC/PMM recovery.

| Boot | RAM | Result | PMM frames before → after | Handles / shell / process slots | Processes created / terminated / reaped | User faults | Invariant failures |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| BIOS | 64 MiB | PASS | 14,739 → 14,739 | 0 / 0 / 0 | 8 / 8 / 8 | 1 | 0 |
| BIOS | 128 MiB | PASS | 31,090 → 31,090 | 0 / 0 / 0 | 8 / 8 / 8 | 1 | 0 |
| BIOS | 256 MiB | PASS | 63,792 → 63,792 | 0 / 0 / 0 | 8 / 8 / 8 | 1 | 0 |
| UEFI | 128 MiB | PASS | 19,082 → 19,082 | 0 / 0 / 0 | 8 / 8 / 8 | 1 | 0 |

The single user fault in each configuration is the test's intentional Aero Two crash used to verify containment and recovery. The full runner summary is `build/verification/phase9e/runner-summary.json`; serial logs, screenshot assertions, and per-configuration results are under `build/verification/phase9e/`.

The separate QMP responsiveness runs passed under both TCG and WHPX. They returned PMM to 31,090 / 31,094 frames respectively, with zero open handles, zero shell status/process slots, five processes created and reaped, zero user faults, and zero invariant failures. Performance logs, JSON metrics, and screenshots are under `build/verification/phase9e1/baseline-tcg/`, `baseline-whpx/`, `final-tcg-verified2/`, and `final-whpx-verified/`.

## Interactive check still needed

The headless QMP runs verify rendering, pointer routing, buttons, text input, dragging, resizing, Light/Dark Mode, traffic-light closure, crash isolation, and cleanup. They cannot establish the subjective pointer feel reported in the Phase 9E video. Run the visible session with:

```powershell
.\scripts\Run-Aero.ps1
```

At the Seyrix shell, enter `aerocomp`. For an optional WHPX comparison, use `.\scripts\Run-Aero.ps1 -Accel whpx`.

1. Move the pointer around the empty desktop.
2. Open Aero UI Demo and move the pointer over its window.
3. Click the buttons and enter text in the field.
4. Drag the window by its title bar, then resize it from an edge or corner.
5. Close it with the red traffic-light control.
6. Repeat with Aero One and multiple windows open.
7. Switch between Light and Dark Mode and repeat pointer movement and closure.

Automated acceptance is complete. Whether ordinary interactive use now feels responsive remains pending this manual check. The prior active Phase 9E report is preserved in Git history (`81076ac`); no hardware or physical-disk test was performed.
