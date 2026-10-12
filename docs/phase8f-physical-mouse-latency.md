# Phase 8F physical mouse latency investigation — 2026-10-11

Physical observation supplied by the user: native graphics and USB mouse work,
but the cursor visibly delays and catches up. Physical latency acceptance remains
**PENDING**. This investigation stays in Phase 8F; it changes no storage
authorization, writes no physical disk and preserves previous work/evidence.

## Mechanism and evidence

Confirmed software bottleneck: every dequeued event previously regenerated an
8192-pixel tile at the old cursor location and another at the new location.
Each PRESENT copied 32768 bytes through validated usercopy, converted RGB masks
per pixel, wrote the framebuffer and issued sfence under IRQ exclusion. Even
keyboard press/release events invoked that path. An update therefore submitted
16384 pixels / 65536 user bytes, instead of the cursor's 140-pixel area twice.
The FIFO retained every intermediate absolute mouse position. A consumer slower
than its producer replays stale positions, matching the reported catch-up symptom.
IRQ-masked presentation can additionally delay delivery and rearming of the
controller's single outstanding mouse TD.

The retained original production queue and current production queue were linked
against the same deterministic host workload: pause consumption, deliver 500
reports (+1 X each, advancing the fake clock 10 ms/report), then drain.

| Measurement | Original | Improved |
| --- | ---: | ---: |
| Events dequeued | 129 (128 moves plus RESYNC) | 1 latest move |
| Movement reports lost to overflow | 372 | 0 |
| First visible candidate X | 513 | 1012 |
| Final X | 1012 (RESYNC) | 1012 (MOVE) |
| Cursor update submitted pixels | 16384 | 280 |
| Cursor update usercopy bytes | 65536 | 1120 |

The pixel/usercopy reduction is 98.29%, or 58.51 times less work by area.
This proves a stale-queue mechanism and reduced work, **not the physical PC's
exact root cause or an end-to-end latency reduction**. IRQ routing, physical
report frequency and framebuffer speed still need the new hardware evidence.

Evidence is retained separately in `build/verification/phase8f-latencybefore/`,
`phase8f-latencybefore-ordinary/`, `phase8f-latencyafter/`,
`phase8f-latencyafter-ordinary/`, `phase8f-latencyfinal/`,
`phase8f-latencyfinal-ordinary/` and `phase8f-latency/`.
`burst-comparison.json` records the paired production-queue experiment.
The original sources and USB image are retained in the latency directory.

## Complete latency path

1. xHCI interrupt moderation remains 1 ms; normal report delivery is IRQ driven.
   The 250 ms topology worker checks attach/detach/hubs; it is not the ordinary
   mouse-report consumer. Diagnostic polling remains bounded and restores IRQs.
   Event draining consumes at most 64 entries, validates cycle ownership and
   acknowledges EINT/IP and ERDP/EHB. No routing/moderation change was justified.
2. A matching slot/DCI/TRB completion validates connection, parent suppression,
   completion status and residual. HID parses the signed three-byte boot prefix;
   trailing bytes remain allowed. Graphics receives copied scalar data before
   the same private DMA buffer is rearmed. Parsing/queue/rearm instrumentation
   performs fixed-size clock reads/counter updates, with no new ISR logging,
   allocation, waiting or framebuffer operation.
3. Graphics clamps each individual delta, preserving edge behavior, then
   replaces only an adjacent tail MOVE with the same button state. The newest
   absolute coordinates and sequence survive. Buttons, keys, disconnects and
   pending overflow are barriers. Sequence gaps are valid; coalescing is counted
   separately from dropped events. Button changes still follow the movement in
   their own report. Unrecoverable full-queue losses retain the existing later
   RESYNC contract; coalescing never silently hides a dropped button barrier.
4. EVENT checks PID/token and copies before dequeue. WAIT atomically registers
   a waiter with IF clear and uses the existing syscall blocking path. Delivery
   wakes it; cancellation/release clear it. This replaces the empty-queue spin.
   Waking marks the thread READY; the existing scheduler retains its four-PIT-
   tick quantum (about 40 ms) and immediate scheduling from idle. Queue age can
   therefore include scheduler delay; no global priority/quantum change was
   justified by the current hardware evidence.
   Keyboard, button and disconnect events retain FIFO ordering and processing.
5. The demo keeps its original tiled initial scene. Cursor updates restore only
   the previous 10x14 rectangle and draw the new one through a second bounded
   surface sharing private scratch RAM. Unrelated keyboard events do not redraw
   the cursor. Button color, Q/C/K behavior and disconnect handling remain.
6. PRESENT keeps complete-span usercopy, staging, clipping, RGB conversion,
   console locking, exclusive ownership and sfence. No device mapping or new
   framebuffer fast path was introduced. There is no scanout/vsync timestamp;
   "presentation" measures syscall submission through the stores/fence, not
   panel scanout or human-visible response.

## Bounded timing diagnostics and limits

Per mouse attachment: delivered matching-completion interval min/max/count and
maximum successful parse/queue/rearm duration. These appear in the existing
bounded worker/retirement diagnostic blocks alongside ISR/poll/valid/invalid
counts. Intervals are completion delivery intervals, not hardware USB timestamps;
stationary time between changed reports naturally enlarges them.

Per graphics lease: queue peak, maximum age of dequeued samples, coalesced moves,
drops, delivered graphics-report intervals, presentations/submitted pixels,
presentation duration maximum, user render duration maximum and complete cursor
update duration maximum. Each coalesced sample's age starts at the newest report;
discarded samples are counted, not aged as though still queued. Snapshot memory
is fixed; summaries print once on lease cleanup outside the ISR. `latency` and
`latencybaseline` demo modes also print a decimal summary after releasing graphics.
Render/frame durations come from the demo and are diagnostic, not security data.

The existing `kernel_time_ns()` counts delivered PIT periods, approximately
10,000,150 ns on this build. **Masked time is lost.** Presentations run with IF
clear, so their clock measurements can be zero regardless of real duration.
Sub-tick rendering/service work also reads zero. Do not interpret this as zero
latency, or turn these numbers into a physical latency claim. This limitation
is printed with the on-screen summary. No TSC calibration, busy timing loop or
timer reprogramming was added.

Preliminary ordinary QEMU observation: queue peak 2, maximum event age roughly
50–60 ms, zero measured presentation/render/service durations. Sparse scripted
reports arrive roughly 260–290 ms apart because the test pauses for screenshots;
that does not measure a mouse's nominal polling rate. The final comparison test
records final measurements in its result JSON; these preliminary figures remain
historical evidence, not acceptance thresholds.

## Regression scope

Host tests cover 500-report bursts, latest absolute coordinates, clamping,
move/button/key barriers, all three button transitions, full-tail coalescing,
overflow across a dropped button, recovery, failed usercopy, foreign diagnostic
access, blocking wake, stale handles/tokens and per-lease diagnostic/queue reset.
Production USB descriptor, boot-report, rearm, storage/topology/quarantine and
console/pixel tests are also run. QEMU checks 64/128/256 MiB fixture kernels and
an ordinary 128 MiB kernel, exact pixels, buttons, Q/C, held-button disconnect,
replug, fault/forced cleanup, lease reuse and exact PMM/process/handle recovery.
USB IRQ-mode/hotplug/poll restoration and raw-image tests use distinct new logs.
Earlier Phase 8A–8E evidence stays intact; these entire suites are not rerun.

Final ordinary QEMU renderer comparison (`phase8f-latencycompare/ram-128-result.json`):

| Metric, including startup and clipping | Large cursor | Small cursor |
| --- | ---: | ---: |
| Presentations | 147 | 147 |
| Submitted pixels | 1,204,224 | 1,083,444 |
| Queue peak | 2 | 2 |
| Maximum dequeued event age | 50,000,750 ns | 60,000,900 ns |
| Maximum render duration | 10,000,150 ns | 10,000,150 ns |
| Maximum presentation / cursor frame duration | unresolved (0) | unresolved (0) |

The 15 cursor presentations account for the measured 120,780-pixel difference;
the shared initial scene/clipping dominate total pixels. This sparse QEMU test
**does not demonstrate lower elapsed latency**. In particular its queue-age
maximum includes startup and keyboard samples and is higher in the small-cursor
session. The burst test establishes stale-queue elimination for adjacent moves;
the pixel totals establish reduced presentation work. Hardware measurements
must establish the perceived latency improvement.

PASS: final host cases; 64/128/256 MiB graphics fixtures and ordinary 128 MiB;
INTx/MSI/MSI-X, hub hotplug, dedicated polling fixture/restored IRQ delivery;
ordinary renderer/diagnostic modes; initramfs and raw-image corruption controls.
The initial PollExpected invocation accidentally used the normal IRQ image and
failed its polling-evidence precondition. Its logs are preserved separately;
the corrected `Build.ps1 -UsbPoll` run passed with suffix `latencyfixture`.

New image: `build/seyrix-usb.img`, 134,217,728 bytes.
SHA-256: `64E7DE057BD297CA7A45C43A9DA80321299C851F7F655EEAF0A9AA9540AB60BB`.
The original image remains unchanged with SHA-256
`EE80C26A7AB4F1A324196A39583BF86FC898AF23AF64F1538EA2835A014902FB`.
The physical manifest verifies that kernel/demo/initramfs match the final
ordinary QEMU-tested bytes and retains a final source/payload snapshot.
PASS: the delivered raw image also boots through UEFI as snapshot-backed USB
storage in QEMU, with USB-only keyboard shell and exact PMM recovery. Its
SHA-256 was unchanged by the raw-image boot test.

## Exact physical testing instructions

1. Flash only the intended boot USB using your established flashing procedure
   with `build/seyrix-usb.img`. Verify the image against
   `build/verification/phase8f-latency/physical-image-manifest.json`. The agent
   only creates/validates workspace files; do not enable storage write tests.
   Boot the same UEFI PC, with a USB boot keyboard and the same mouse/port/hub.
   Record mouse model, connection arrangement and display resolution.
2. Run `graphicsdemo latency`. Avoid Q/C/K during movement testing. Wait for
   the scene, then move horizontally/vertically slowly for five seconds, make
   rapid reversals/circles for ten seconds, then stop sharply. Record whether
   catch-up continues after stopping and approximately how long. If possible,
   film both the physical mouse and screen together at 120/240 fps; repeat each
   start/stop five times. Report camera frame rate and frame-count lag rather
   than deriving physical latency from the PIT diagnostics.
3. Press/release left, right and middle individually, including while moving.
   The cursor must be yellow whenever any button is held, white after all are
   released, with no stuck state. Unplug only the mouse while holding a button,
   wait two seconds, verify white cursor/application survival, then reconnect
   and test movement/buttons again. Use the keyboard independently.
4. Press Q deliberately. Photograph the decimal latency summary, including
   queue peak/age, coalesced count, drops, intervals, pixels and duration maxima.
   Verify shell input and a second graphics launch. If COM1 is available, capture
   115200-baud output for the controller identity, ISR/poll counts and completion
   interval/service summaries; those distinguish upstream delays from queue age.
5. Run `graphicsdemo latencybaseline` and repeat the same movement pattern,
   then Q and photograph the summary. This deliberately restores large cursor
   tiles **on the improved queue/wait path**, so it isolates rendering cost; it
   is not a complete restoration of the old image. Compare to `latency` using
   the same PC/port/mouse/resolution and film setup. The original complete image
   remains `build/verification/phase8f-latency/previous-physical-usb.img` if a
   full before/after physical comparison is needed.
6. In a fresh demo, press C once to exercise clipping, then Q; in another fresh
   launch press K to test fault cleanup. Confirm the shell returns and graphics
   can be acquired again. Do these after the latency recordings because clipping
   deliberately changes the background and affects presentation totals.
7. Return observations/video frame counts, both summaries, controller logs if
   available, button/unplug/replug/keyboard/cleanup results and any spontaneous
   exit or retirement message. Physical latency stays PENDING until confirmed.

If report delivery is sparse with large intervals while continuously moving,
investigate the IRQ/device/rearm path next. Small event age with visible lag
points toward rendering/framebuffer/scanout or delayed upstream delivery.
Large event age and queue peak identify downstream scheduling/ordered-event
backlog. Zero duration readings cannot distinguish those mechanisms alone.
