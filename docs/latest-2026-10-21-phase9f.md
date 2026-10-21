# Seyrix Phase 9F — Aero UI Framework Expansion & Rendering Optimization

**Status: AUTOMATED PASS; MANUAL INITIAL-FRAME VERIFICATION PENDING.**

Date: 2026-10-21. The final source passed the host suites and the required
BIOS/UEFI QEMU matrix. No Orbit application, GPU driver, physical disk, or
physical hardware test was started.

## Findings and launch measurements

The old launch probe created the Aero UI Demo process quickly, but then waited
4.15 s under WHPX and 16.44 s under TCG before the client reported its first
complete image. The visible-window crop changed as pixels arrived. This puts
the dominant delay after process creation, in C++/widget initialization,
full-window rendering, and the copied pixel-message path. The old run did not
have enough stage markers to separate those costs. Its first changed screenshot
was an incomplete window and is not a comparable “complete window” result.

The updated path coalesces dirty drawing, uses row-local run-length pixel
messages when they are smaller, sends/receives bounded batches of up to eight
IPC records, and keeps the window hidden until complete pixel coverage is
verified. It then composes the client with Aero chrome and submits one bounded
initial snapshot. The complete-window result fell from 4,221.741 ms to 204.424
ms under WHPX and from 16,490.452 ms to 477.130 ms under TCG (95.2% and 97.1%
less observed time respectively).

All launch probes used 128 MiB BIOS q35 QEMU with one vCPU, xHCI keyboard and
mouse, no physical disks, and host `time.monotonic_ns` backed by Windows
QueryPerformanceCounter. The reported clock resolution was 100 ns; the serial
observer sampled every 1 ms and screenshots every 10 ms. These are host
observation bounds, not guest cycle timestamps or display scanout timestamps.

| Accelerator | Baseline first changed window | Final first complete window | Baseline stable complete | Final stable complete |
| --- | ---: | ---: | ---: | ---: |
| WHPX | 28.410 ms (partial) | 145.016 ms | 4,221.741 ms | 204.424 ms |
| TCG | 26.443 ms (partial) | 419.155 ms | 16,490.452 ms | 477.130 ms |

The final probe observed process creation at 8.803 ms under WHPX and 7.574 ms
under TCG. ELF-load begin/end and process-created markers landed in the same
serial observation sample, so ELF loading/mapping duration is unresolved, not
zero. C++ runtime and framework begin/end markers also collapsed into one host
poll sample; their separate durations are unavailable. Window registration was
observed at 55.276 ms (WHPX) and 101.433 ms (TCG), first pixel submission at
69.298 ms and 189.133 ms, and client render completion at 76.382 ms and 201.825
ms. The combined first-pixel-to-client-render-complete interval was about 7.084
ms and 12.692 ms. From client-ready to completed software composition, the
observed intervals were 23.428 ms and 195.457 ms. Begin/end of the final kernel
presentation were not separable at this observer resolution. No per-message
IPC cost or isolated kernel pixel-copy time can be claimed.

The guest diagnostic clock reported `TSC_HZ=0` and PIT fallback ticks of about
10,000,150 ns. It cannot resolve sub-tick rendering, percentiles, or a reliable
resize-only duration. The stress harness records QMP injection and compositor
counters, but does not convert host injection time into guest resize render
time.

## Initial frame and IPC

Initial-frame completion is an implicit commit barrier on the existing Aero
protocol v1 `READY` message. The compositor keeps the new window hidden,
validates each bounded pixel span, and records exact per-pixel coverage. A
duplicate `READY` or a frame with holes is rejected. Valid completion composes
the full visible window, rounded frame, shadow, traffic lights, current Light or
Dark appearance, and cursor into one bounded frame surface before presentation.
Messages still arrive in bounded batches, with graphics input drained between
client batches. A malformed, incomplete, or exiting client is removed without
showing partially received pixels. This is coherent software presentation; it
does not synchronize physical scanout or guarantee no panel tearing.

The additive graphics operation `GFX_CREATE_FRAME` (18) accepts a private
XRGB8888 buffer up to 768×512 for that startup snapshot. Existing routine
surfaces remain limited to 256×128. The kernel validates the whole descriptor
and backing range and copies through its bounded staging buffer; apps receive no
compositor or kernel pointers and no shared memory. IPC operations 6/7 add
all-or-nothing send batches and bounded receive batches of one to eight
existing 272-byte IPC v1 records. Single-message IPC remains compatible.

For the 640×360 demo image, the final run measured 230,400 client pixels,
921,600 bytes in the private client buffer, 580 pixel messages in 73 send
batches and 73 compositor receive batches, and 90,128 bytes of Aero pixel
message payload. The payload figure excludes fixed IPC record padding and is
about 90.2% below the 921,600 bytes of raw pixel data. The composed window
snapshot covered 259,504 pixels; buffer capacity was 393,216 pixels. It took
one compositor presentation. An instrumented pre-barrier run with the same
compressed pixel stream took 42 tile presentations, and the first-visible to
complete screenshot crop changed at 227,016 pixel locations. The final probe
changed zero pixel locations between first visible and stable complete.

The old launch-baseline serial log predates per-frame IPC counters, so its
initial-message count and payload bytes are unavailable. The separate stress
workload recorded these totals before and after the graphics changes; event
counts and demo content differ slightly between runs, so these totals are
descriptive rather than a normalized per-event comparison:

| Accelerator | Pixel messages before → after | Presentations before → after | Input queue drops after |
| --- | ---: | ---: | ---: |
| WHPX | 24,297 → 10,226 | 22,739 → 9,489 | 0 |
| TCG | 20,669 → 7,040 | 17,921 → 5,917 | 0 |

The final WHPX and TCG stress runs injected 352 and 495 mouse events during
client pixel damage, with queue high-water 2 and no dropped graphics events.
The launch probe injected 41 WHPX and 138 TCG cursor events across the initial
presentation interval. The coarse stress event-age maximum was 60.0009 ms on
WHPX and 370.00555 ms on TCG. These figures do not establish a no-lag guarantee;
TCG remains slower under synthetic load, and manual cursor responsiveness is
still for the user to confirm.

The final TCG `AERO_PERF_DAMAGE_TILE_MAX_NS` was 190.00285 ms; that counter
includes the newly added full initial composition/presentation interval and is
not a resize-only cost. Resize-only render time is unavailable with the PIT
clock. The automated resize path verified pixels and cleanup, and the app
reported 1,785,856 bytes as its page-rounded live dynamic-allocation high-water
while replacing buffers. The initial client pixel buffer measured 921,600
bytes. The compositor and kernel each reserve a 768×512 snapshot buffer of
1,572,864 bytes, and routine composition retains its 32 KiB tile. These are
buffer capacities, not a measured whole-system RSS; the compositor also has
three fixed maximum-size client stores.

## Memory model and UI framework

The C++ runtime retains its 16 KiB, 16-byte-aligned coalescing heap for small
objects. Larger allocations use new syscall 25 private process regions, page
rounded and reclaimable by exact base address. The process layer caps total
owned mappings at 1,536 pages and tracked regions at 32; the runtime tracks at
most 64 large allocations. Process teardown reclaims all remaining mappings.
There is no hosted allocator, shared app memory, or garbage collector.

`Window` now allocates a pixel buffer for the current client dimensions, with
checked multiplication and bounds of 96×64 through 640×360. A resize allocates
the replacement before changing the current buffer, preserves the old buffer
on allocation failure, and frees replaced storage after the compositor accepts
the new size. If allocation fails, the client sends `RESIZE_REJECT` and keeps
the previous valid content.

The framework now has vertical `ScrollView` with clipping, wheel input,
hit-testing after scroll, clamped offsets, and an interactive scrollbar;
`ListView` with at most 128 entries of 63 bytes each, visible-row drawing,
keyboard and pointer selection, scrolling, and focus/selection states; and
vertical/horizontal layouts with padding, spacing, minimum sizes, flexible
weights, nesting, and resize relayout. Horizontal scroll is not implemented.
`TextField` now supports cursor placement, Backspace/Delete, Home/End,
Left/Right, shift-selection, and horizontal scrolling. Editing remains an ASCII
subset; unsupported printable input becomes `?`. Full Unicode editing, shaping,
and bidirectional text are not implemented. Inter Regular/Semibold, Noto Sans
fallback, existing palette behavior, rounded corners, and Aero spacing remain.

`Application::make` owns at most 64 widgets. Containers adopt their children,
limit each node to 16 children, reject cycles, and limit nesting to eight.
Removing a child destroys its subtree. Focus, hover, and pointer capture are
cleared before destruction; destruction requested during event dispatch is
deferred until the callback returns. Bounded root-first shutdown cleanup
destroys remaining allocations once. The framework does not use a general
garbage collector.

The demo now exercises resizing, scroll views, list selection, nested layouts,
buttons, labels, text editing, both appearances, redraws, and orderly close.
The three-item app registry and Aero One/Aero Two regression apps remain.
Orbit was not started. The controls provide a usable base for Orbit's UI, but a
real file manager will need paging or a larger model than the current 128-row
list limit, plus its own storage integration.

## Verification

`.\tests\Phase9E.ps1` completed with `Phase 9E result: PASS` on the final
source. It ran the existing Phase 9B/9D regressions, Aero graphics/core and C++
framework host tests (including malformed IPC, allocation failure, resize,
widget destruction/focus cleanup, scroll bounds/hit testing, list navigation,
text boundaries, and damage behavior), rebuilt the canonical `build/seyrix.iso`,
and passed:

| Boot | RAM | Result | PMM frames before = after | Created / terminated / reaped | Handles, process slots | Intentional user faults | Kernel invariant failures |
| --- | ---: | --- | ---: | ---: | --- | ---: | ---: |
| BIOS | 64 MiB | PASS | 14,328 | 8 / 8 / 8 | 0 / 0 | 1 | 0 |
| BIOS | 128 MiB | PASS | 30,679 | 8 / 8 / 8 | 0 / 0 | 1 | 0 |
| BIOS | 256 MiB | PASS | 63,381 | 8 / 8 / 8 | 0 / 0 | 1 | 0 |
| UEFI | 128 MiB | PASS | 18,670 | 8 / 8 / 8 | 0 / 0 | 1 | 0 |

Each matrix run ended with zero open IPC handles, zero occupied process slots,
shell status 0, and four baseline thread slots. Its single user fault was the
intentional Aero Two crash-containment case. `build/verification/phase9e/`
contains the matrix results and screenshots. Launch timing evidence is under
`build/verification/phase9f-final-launch-whpx/` and `...-tcg/`; the final
responsiveness JSON and serial logs are under `phase9f-final-perf-whpx/` and
`phase9f-final-perf-tcg/`.

Both final TCG and WHPX performance runs returned PMM to the initial count,
reaped all five stress processes, closed every handle, and reported zero input
drops and zero kernel invariant failures. `TSC_HZ=0` remained in these QEMU
configurations. The named guest duration/percentile fields are therefore
coarse, unavailable, or zero when unmeasurable; none are presented as precise
FPS or latency percentiles.

Host performance commands used the final ISO:

```powershell
. .\scripts\Common.ps1
$q = Get-Qemu
$py = Find-Tool 'python3' 'SEYRIX_PYTHON'
Invoke-Tool $py @("$script:Root/tests/phase9f_launch.py", $q, "$script:Build/seyrix.iso", 'whpx', "$script:Build/verification/phase9f-final-launch-whpx")
Invoke-Tool $py @("$script:Root/tests/phase9f_launch.py", $q, "$script:Build/seyrix.iso", 'tcg', "$script:Build/verification/phase9f-final-launch-tcg")
Invoke-Tool $py @("$script:Root/tests/phase9e1_perf.py", $q, "$script:Build/seyrix.iso", 'whpx', "$script:Build/verification/phase9f-final-perf-whpx")
Invoke-Tool $py @("$script:Root/tests/phase9e1_perf.py", $q, "$script:Build/seyrix.iso", 'tcg', "$script:Build/verification/phase9f-final-perf-tcg")
```

## Manual check and remaining limits

The automated first-visible screenshot matched the stable-complete screenshot
within the window crop (`initialFrameAtomic=true`, zero changed pixel
locations). This confirms no partial logical client frame was sampled by QMP;
physical scanout tearing is not tested. **AUTOMATED PASS; MANUAL INITIAL-FRAME
VERIFICATION PENDING.** Physical graphics and input hardware remain untested.

To check interactively:

```powershell
.\scripts\Run-Aero.ps1 -Accel whpx
```

At the Seyrix shell, enter `aerocomp`, then launch Aero UI Demo from the Dock.
Open and close it repeatedly; move the mouse during launch; resize it in each
direction; scroll the container; select list entries with mouse and keyboard;
edit text; open multiple windows; switch Light/Dark Mode; and confirm the
desktop remains smooth.

Outstanding limits are the 10 ms guest timer fallback in these QEMU runs,
unresolved per-stage ELF/runtime/IPC/copy timing, no isolated resize-duration
measurement, the bounded 128-row/63-byte list, ASCII-only editing, no horizontal
scroll view, and no physical scanout synchronization. No physical disk was
attached or written.
