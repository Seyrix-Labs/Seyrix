# Phase 8F physical mouse latency optimization

Date: 2026-10-11. Scope: Phase 8F only. Physical latency acceptance is **PENDING**.
The user confirms native Ring 3 graphics, USB motion/buttons, Q exit and shell
restoration on UEFI hardware. Those functional results do not establish latency.
No physical storage authorization or write policy changes are included.

## Before evidence and confirmed bottlenecks

The supplied physical summary reports approximately 76 ms maximum event age,
20 ms maximum cursor frame time, queue peak 2, zero drops, 1,396 coalesced moves
and 2,929 presentations. The old delivered-PIT clock loses masked time and has
approximately 10 ms resolution. These are diagnostic maxima, not accurate
mouse-to-screen latency, medians or p95 measurements.

The scheduler source confirms that ordinary `thread_wake` only changes BLOCKED
to READY. A non-idle current thread keeps its remaining four-PIT-tick quantum.
The existing IRQ return path makes a scheduling decision only after the quantum
expires, from idle, or with a pending request. Thus a graphics consumer can wait
approximately 40 ms after waking from the start of a CPU-bound slice. Additional
READY peers can extend that delay. There was no interactive priority policy.

The deterministic production-scheduler test reproduces four delivered ticks
before ordinary wake scheduling. The event wake path takes one tick from a fresh
slice, or the next eligible IRQ return after at least one tick has elapsed. This
is evidence of a software scheduling mechanism, not physical end-to-end timing.

Before source files and the complete physical image are preserved under
`build/verification/phase8f-optimization/before/`. The before image SHA256 is
`64E7DE057BD297CA7A45C43A9DA80321299C851F7F655EEAF0A9AA9540AB60BB`.
The separate ordinary before QEMU comparison is
`build/verification/phase8f-optimization-before/ram-128-result.json`.
Older Phase 8F evidence remains historical and unchanged.

To reproduce verification, run sequentially from the repository root:

```powershell
./tests/Phase8F.ps1 -SkipRegression -EvidenceName phase8f-optimizationverified
./tests/Phase8FOptimizationTail.ps1
```

The tail tests focused host cases, a CPU-load graphics fixture, the existing
scheduler/register/PIT regression, ordinary 64/128/256 MiB graphics, USB IRQ/hub
regressions, raw-image corruption rejection and snapshot-backed UEFI USB boot.
Do not run another build or image consumer concurrently with these scripts.

## Implemented changes

Graphics queue delivery uses `thread_wake_event` only when a registered blocked
consumer successfully becomes READY. It requests early scheduling; it never
switches inside the USB callback or while device/queue locks are held. Decisions
use the existing IRQ return and deferred preemption paths. Interrupt frames that
entered with IF clear do not call the scheduling return path. Nested preemption
disable still defers switching until the existing safe point.

Every intervening non-idle slice receives at least one delivered PIT tick.
The request survives intervening READY peers until its target runs or is no
longer READY. Selection retains round-robin order, skips idle when real work is
ready and preserves CR3/RSP0/one-RUNNING-thread checks. Repeated reports cannot
request additional wakes while the consumer is already READY. Normal quantum
remains four ticks; non-graphics wake behavior is unchanged. This avoids inserting
a preferred target that could starve CPU peers. Delivered ticks are not a precise
elapsed-time guarantee: IRQ exclusion and firmware stalls still delay service.

A separate diagnostic clock uses invariant TSC only with TSC, SSE2, RDTSCP and
invariant-TSC capabilities. It checks three finite PIT-counter calibration
samples within 2%, accepts 1 MHz through 10 GHz, and cross-checks the CPUID
crystal ratio within 5% when complete ratio/crystal information exists.
Calibration latches the already-owned channel 0 counter; it does not change the
PIT mode/divisor, reprogram another timer or change IRQ routing. Calibration
runs at startup with IF clear, never in a callback. Runtime reads use RDTSCP
and LFENCE, integer conversion, saturation and a monotonic clamp.

The high-resolution diagnostic clock quantizes results to 1 us. That is output
granularity, not a guarantee of 1 us absolute accuracy. Calibration uncertainty,
PIT oscillator tolerance, read overhead, SMI/firmware pauses and virtualization
remain limitations. Sampling assumes counter reads do not miss entire PIT
periods; repeated stable calibration and the optional crystal cross-check reduce
but cannot eliminate that risk. A backwards TSC read freezes diagnostic time
until it catches up; no backward timestamp escapes. This is a single-CPU clock
contract; it makes no claim about SMP synchronization or suspend/resume.

Unsupported/unstable clocks safely retain delivered-PIT diagnostic time. The
clock source, calibrated frequency and resolution are exposed in diagnostics.
PIT fallback prints its masked-time limitation and suppresses p50/p95 claims.
Kernel timeout, scheduler and storage clocks still use their existing PIT APIs.

## Instrumented stages

Fixed histograms contain 24 buckets, starting at 1 us and doubling each bucket;
the last bucket is unbounded. Snapshots report sample count, p50/p95 bucket upper
bounds and observed maximum. They are not exact quantiles. Empty stages have no
samples. On PIT fallback, nonempty p50/p95 fields use `UINT64_MAX` for unresolved;
the physical screen explains the limitation instead of displaying that sentinel.
The IRQ path does no allocation, sorting, logging, waiting or timer calibration.

| Stage | Measurement boundaries |
| --- | --- |
| 0 Parse | Matching active xHCI completion handling through HID parsing, including completion validation |
| 1 Enqueue | Parsed mouse report through graphics scalar processing and event enqueue/coalescing |
| 2 Wake | Successful event wake request through return from the consumer's atomic graphics wait |
| 3 Age | Latest queued mouse/button sample through validated EVENT copy/dequeue |
| 4 Receive | Kernel dequeue timestamp through the application's immediate EVENT_RECEIVED syscall |
| 5 Render | Application clock calls surrounding private cursor/tile rendering |
| 6 Copy | PRESENT entry timing through complete-span usercopy into staging |
| 7 Present | Staging copy completion through framebuffer conversion, stores and SFENCE |
| 8 Cursor | Latest queued mouse/button sample through both cursor presents and CURSOR_DONE syscall |
| 9 Rearm | Rearm call through TD/doorbell submission completion |

Stage 8 includes enqueue-to-dequeue, application work, two presentations and
diagnostic call overhead. It excludes physical sensor sampling, USB delivery
before completion handling, display scanout and panel response. Stage 4 includes
the application's extra syscall; it is a bound on observable software delivery,
not an exact user instruction timestamp. Stage 5 includes startup tiles and
application-provided diagnostic durations, which are not security inputs.
Stage 2 counts actual blocked wakes, not every event. Stage 3 counts delivered
mouse/button samples; coalesced-away moves are not included in its distribution.
Completion intervals include stationary periods and are not device polling rates.

The existing graphics diagnostic ABI remains 104 bytes. New operations 13–15
provide a separate 336-byte stage snapshot and application delivery/cursor marks.
They require the existing PID/token ownership checks and validated usercopy.
Histograms reset per graphics lease. Serial cleanup prints all stage snapshots;
`graphicsdemo latency` prints a compact screen summary after Q.

## Framebuffer and USB audit

PRESENT copies at most 32,768 validated user bytes into private kernel staging
before any framebuffer writes. It converts RGB masks per pixel, clips signed
coordinates, takes the console IRQ-save lock, writes aligned volatile 32/16-bit
pixels where supported, and finishes with SFENCE. The syscall enters with IF
clear, so the copy and the presentation both exclude interrupts. The lock covers
graphics mode/writer gates and protects against terminal output/restoration.
One cursor update retains two 10×14 submissions (280 pixels, 1,120 bytes).
No user framebuffer mappings, cache-policy changes or partially validated writes
are introduced. Opening interrupts inside this syscall would require protecting
shared staging, surface/lease lifetime, process cancellation and console state;
that change lacks trustworthy physical stage timing and is deferred.

xHCI moderation remains 4,000 units, documented in source as 1 ms. Endpoint
interval scheduling and IRQ-mode selection are unchanged. Normal report handling
is IRQ driven; the topology worker's periodic delay is not the mouse report
consumer. The matching slot/DCI/TRB completion validates status/residual and
connection ancestry, parses the boot prefix, sends copied scalar values and
immediately rearms the same private DMA buffer. Mouse TDs remain endpoint-sized,
including the 3/4/8-byte compatibility fix. Disconnect suppresses descendants
and retires DMA before reuse. MSI-X/MSI/INTx and diagnostic polling retain their
existing ownership/restoration paths. Physical completion frequency and rearm
cost require the new hardware measurements; no moderation change is justified.

## Verification and measured improvements

Focused host tests execute production scheduler and clock code with architecture
services replaced by controlled hooks. They check the ordinary four-tick path,
event wake after zero/one/two/three elapsed ticks, no inline switching, stale wake
rejection, nested preemption disable, intervening READY peers and repeated-wake
fairness. Clock cases cover absent capabilities, unstable calibration, crystal
mismatch, valid calibration, elapsed masked time, backward reads, caller IF
preservation, PIT fallback, saturation and histogram rank boundaries.

Production graphics host cases cover 500-report coalescing bursts, clamp behavior,
button/key/disconnect barriers, dropped-button overflow, failed-copy ordering,
foreign diagnostic access, per-lease reset and cursor completion sample counts.
USB host cases exercise endpoint-sized report/rearm behavior, disconnect,
quarantine and DMA reuse. Console cases cover clipping, RGB conversion, rendering
guards, graphics gating and terminal restoration at 16/24/32 bpp.

The measured scheduler improvement is **4 to 1 simulated delivered ticks** for
a fresh CPU slice and **no remaining-quantum wait** at eligible IRQ return after
one tick. Every READY peer progresses under repeated requests. This is not a
measured physical latency improvement. QEMU TCG uses PIT fallback on this machine;
its sub-tick stage durations and physical p50/p95 remain unresolved.

The paired ordinary 128 MiB sparse QEMU runs show the same small-cursor queue
peak (2), maximum overall event age (50,000,750 ns), 147 presentations and
1,083,444 submitted pixels before and after. The overall age includes startup
RESYNC and keyboard events. Both runs report unresolved zero presentation
duration; the after cursor-frame maximum also reads zero. These observations
**do not establish an elapsed latency improvement**. The new small-cursor stage
block records 7 delivered mouse/button samples, 10 blocked wakes, 147 copy and
presentation samples, and 7 rearm samples. Their PIT p50/p95 remains unresolved.
The stage counts verify coverage, not timing accuracy.

Final acceptance results, payload hashes, QEMU profiles and image hash are recorded
in `build/verification/phase8f-optimization/acceptance.json`. Full historical
Phase 8A–8E suites are not rerun; focused relevant regressions have separate logs.
The initial CPU-load attempt used a stale independently built demo and failed its
load-progress assertion. The corrected demo/load run passed. An initial graphics
runner later failed rebuilding an ISO held by a concurrently running QEMU; that
FAIL remains preserved. Final tests run sequentially against source-matching
payloads. Neither failure is represented as final acceptance.

The final tail initially called archive inspection without `-Phase8F`, so the
checker expected 13 records in a valid 14-record graphics archive. The corrected
inspection passes against the same image. The initial FAIL transcript and the
separate final reconciliation PASS remain preserved; no boot or payload rebuild
was needed for this checker correction.

Final QEMU acceptance is **PASS**: source-matching graphics fixtures and ordinary
images at 64/128/256 MiB, the loaded graphics fixture, existing scheduler/register
stress, INTx/MSI/MSI-X, hub hotplug and snapshot-backed raw UEFI USB boot. Ordinary
graphics PMM pairs are 14872/14872, 31223/31223 and 63925/63925. Every graphics
profile has zero final process slots, open handles and invariant failures.
The loaded fixture also recovers 31223/31223 pages and records 918,949,121 CPU
worker iterations. Changed resident footprint versus the before build is not
a leak; each image recovers its own exact baseline. The final map excludes the
CPU-load/force/clock-test fixtures and isolated storage writer symbols.

Final image: `C:\Users\quake\Desktop\Coding\Seyrix\build\seyrix-usb.img`.
Size: 134,217,728 bytes. SHA256:
`96B21EE449DB5B64ACF71B00AD8CED722050A2ECC180D164D95B5B8CD43EEC66`.
GPT/FAT32/UEFI contents and exact embedded kernel/initramfs bytes are validated.
Image hash remains unchanged after the snapshot-backed QEMU USB boot.
The acceptance manifest and `physical-payload/` preserve the delivered bytes.

## Physical retest and repeatable comparison

Use the exact image path and SHA256 in the acceptance manifest. The agent creates
workspace images only. Flash the intended boot USB with the established user
procedure; do not enable storage write tests. Keep PC, UEFI settings, mouse,
USB port/hub, resolution and camera arrangement fixed between images.

1. Boot the preserved before image. Run `graphicsdemo latency`. After startup,
   move slowly horizontally/vertically for 5 seconds, make rapid reversals and
   circles for 10 seconds, then make sudden stops. Repeat five starts/stops.
   Press/release left, right and middle, including during movement. Record any
   catch-up after stopping. Press Q and photograph the full summary.
2. Boot the new image and repeat exactly. Record TSC Hz (zero means PIT), clock
   resolution, queue age/peak, drops, coalescing and frame/presentation maxima.
   On TSC, also record queue p50/p95, wake p95 and cursor software p95 upper bounds.
   Their counts and all ten stage distributions appear in serial cleanup.
3. Film mouse and screen together at a known 120/240 fps where available. Count
   frames from movement onset/stopping to cursor response. Repeat the same
   motions; report median/p95 only with enough valid paired observations and
   camera quantization stated. Software timing alone cannot certify scanout.
4. Run `graphicsdemo latencybaseline` on the new image for a separate renderer
   cost comparison. It restores large cursor tiles while keeping the new queue,
   clock and scheduler. It is not the complete before image.
5. While holding a button, unplug only the mouse. Verify released white cursor,
   application survival and independent keyboard response; reconnect and repeat
   motion/buttons. Q must restore shell input and allow a second graphics launch.
   In fresh sessions use C for clipping and K for fault cleanup, after recording
   timing. Do not mix deliberate clipping/startup work into steady cursor claims.
6. Capture COM1 at 115200 baud if available. Return controller identity/IRQ mode,
   completion interval/service diagnostics and stage blocks with sample counts.
   Return screen summaries, mouse model/topology/resolution, camera frame counts,
   stuck-button/unplug/replug/keyboard/cleanup observations and any failures.

`graphicsdemo latencyload` is an isolated QEMU fixture command; the ordinary
physical kernel rejects its test-only CPU worker. CPU-load fairness is tested in
QEMU and the host harness. Physical CPU-contention results remain unmeasured.

Targets remain under 20 ms typical mouse-to-screen latency, with under 10 ms an
aspiration. **Neither target is achieved or accepted until physical evidence is
returned and confirmed by the user.** Remaining uncertainties include upstream
USB delivery, IRQ exclusion, firmware stalls, calibration on the real CPU,
framebuffer bandwidth, scanout/panel latency and physical behavior under load.
No Phase 8G or 9A work is started.
