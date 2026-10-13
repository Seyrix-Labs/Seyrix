# Phase 8F engineering report

Date: 2026-10-11. **Status: COMPLETE for bounded single-vCPU QEMU acceptance.**

The architecture audit and design preceded implementation. Existing dirty
Phase 8A–8E work, physical storage gates and historical acceptance documents
were preserved. This phase adds graphics and pointer infrastructure only.

## Implementation

`kernel/drivers/graphics.c` provides a single-PID display lease, monotonically
generated tokens and handles, four bounded surface descriptors, a fixed staging
buffer and a 128-event queue. `graphics_abi.h` defines syscall 22 and fixed-width
display/surface/presentation/event layouts. The native header supplies wrappers
and clipped software pixel/rectangle helpers. Existing syscall numbers and
Phase 8E startup/ELF conventions remain unchanged.

The framebuffer driver retains Limine discovery, reserved-aperture validation
and supervisor mappings. Graphics acquisition gates every normal pixel writer;
terminal output still updates its retained model. Kernel-mediated presentation
stages an entire private tile before any device store, clips signed placement
and converts XRGB8888 to the validated hardware RGB masks. Release clears the
aperture and redraws the terminal, including partial edge cells. Completed
process termination invokes the same cleanup before wait/reap. Normal exit,
user faults and forced cancellation share that path.

USB descriptors distinguish boot keyboard protocol 1 and mouse protocol 2.
xHCI arms three-byte mouse TDs and eight-byte keyboard TDs, validates completion
status/residue and malformed reports, and rearms within existing fixed DMA pools.
One boot mouse is admitted across controllers. Disconnect releases tracked
state before notification; uncertain retirement preserves DMA quarantine.
Shutdown also invalidates input state without changing storage quiescence rules.
Keyboard parsing now exposes press/release and modifier transitions while
retaining the original character parser entry point and terminal behavior.

The independent `userland/apps/graphicsdemo/main.c` renders a full display with
one private tile, draws colored rectangles and a software cursor, responds to
all three buttons, and exits with USB Q. It verifies invalid destinations,
invalid lease/handle rejection, surface exhaustion, an unmapped backing buffer
and foreign-process denial through real Ring 3 syscalls. A spawned child tries
the parent's valid token and handle, proving PID isolation. C exercises negative
and extreme clipping; a deliberate UD2 and an isolated cancellation worker
exercise automatic restoration. No application code is linked into the kernel.

## Safety and bounds

The tile limit is 128 by 64 with width*4 stride, at most 32,768 bytes. Four
descriptors do not allocate or map user RAM. Presentation copies all bytes
through Phase 8D usercopy into the static staging buffer, so an invalid tail
cannot partially paint. Dimension/stride/range arithmetic is bounded before
copying; signed placement uses 64-bit arithmetic. No device memory, framebuffer
physical address or kernel pointer enters the ABI. W^X, private CR3, guarded
stacks, VFS and storage authorization remain unchanged.

The graphics object contributes **38,104 bytes of BSS**, including alignment,
as measured by its 0x94d8 linker-map section. This includes 32,768 staging bytes,
5,120 queue bytes and 128 descriptor bytes. Additional framebuffer gating and
USB state are small fixed fields; xHCI's existing DMA pool remains unchanged.
The demo's tile occupies 32 KiB of BSS and its validated ELF has 11 segment pages and needs 12 pages
including the existing initial stack. Clang stack-usage output measures a 248-byte main frame,
an 88-byte draw frame and a 40-byte decimal helper frame. It does not put a surface on its one-page
stack or extend the 1,024-frame process budget. Graphics release allocates/frees
no frames; the ordinary process lifecycle owns application pages.

All producer and syscall operations are bounded and nonblocking under existing
single-vCPU IRQ exclusion. Console spinlocks never encompass allocation,
usercopy or worker waits. No SMP or concurrent DMA-backed surface contract is
claimed. Queue overflow drops newest, retains FIFO order and reports loss/current
pointer state with RESYNC after draining. Invalid event destinations do not
consume queued events. Sequence and handle counters never wrap into reused IDs.

## Measured graphics acceptance

The initial complete graphics matrix uses QEMU q35, TCG, one vCPU, xHCI,
USB keyboard and boot mouse. Each RAM profile runs six graphics owners, six
foreign children and one shell, with 13 created/terminated/reaped processes,
12 waits, one contained user fault, zero live processes/handles/invariant
failures and four resident kernel threads after the shell exits.

| RAM MiB | Graphics PMM before | Graphics PMM after |
| ---: | ---: | ---: |
| 64 | 14883 | 14883 |
| 128 | 31234 | 31234 |
| 256 | 63936 | 63936 |

Each profile samples QMP PPM captures for deterministic background and rectangle
colors, initial cursor, moved cursor and erased old cursor, each button's yellow
press/white release, held-button disconnect reset, clipped negative placement
and terminal replacement. Final terminal checks require its grayscale palette
and exact scaled dollar-prompt glyphs after normal exit, fault and cancellation.
The harness checks actual RGB bytes, not serial
markers. Fault and forced cancellation are followed by another successful
lease, then exact process and PMM recovery. Forced cancellation returns status
125; UD2 returns 134. Host QEMU exit is the harness stop, distinct from native
exit/wait statuses.

`tests/graphics_host.c` links production graphics syscall and HID code against
bounded usercopy/framebuffer seams. It verifies range/stride/dimension rejection,
lease and handle ownership, exhaustion/reuse, copy failures, FIFO/sequence,
queue overflow/resync, clamping, button transitions, disconnect and cleanup.
It also tests software clipping and RGB565/channel permutation conversion.
`usb_host.c` and `xhci_topology_host.c` extend existing production USB parser and
transport tests with mouse descriptor selection, three-byte TDs, signed motion,
buttons, short/reserved-bit rejection, singleton admission and retirement/reuse.
The production framebuffer host harness additionally checks gated terminal
stores, negative/extreme presentation, pitch padding, aperture guards, conversion
and retained terminal restoration at 16/24/32 bpp. These host seams do not prove
hardware isolation; the native QEMU tests do.

## Commands and retained evidence

```powershell
./tests/Phase8F.ps1 *> build/phase8f-full-run.log
# Resume the console/USB tail after its host-link repair:
./tests/ConsoleHost.ps1
foreach ($mode in @('INTx','MSI','MSIX')) { ./tests/UsbKeyboard.ps1 -IrqMode $mode }
./tests/UsbKeyboard.ps1 -IrqMode Both -HubDepth 1 -Hotplug
./tests/Phase8F.ps1 -SkipRegression -EvidenceName phase8f-final
git diff --check
```

The full runner retains kernel, independent ELF, ISO, archive, graphics/USB/console host DLLs,
linker map, source/artifact hashes, per-RAM QEMU commands/PIDs/host exits,
registers, serial/stderr logs and sampled PPM frames. It writes a compact
prior-evidence inventory by default; `-SnapshotPriorEvidence` opts into copying
previous verification directories and root logs beneath `phase8f/prior-acceptance`.
It restores and inspects the ordinary
13-entry image in its finally block; the force fixture is compiled only by
`Build.ps1 -GraphicsTest`, not ordinary or physical builds.

Configured regressions are the Phase 8E host/native matrix, Phase 8D full chain
(memory matrix, Phase 0–5C, physical writer refusal, block/FAT32/SXFS tests,
isolated Phase 8C persistence/live interruption and BIOS/UEFI power), production
USB topology/storage host tests, console host tests and keyboard QEMU tests
under INTx/MSI/MSI-X plus hub hotplug. All configured checks completed successfully, with the initial aggregate failure
and the independent tail continuation reconciled in final acceptance.

Exploratory fixes: the demo needed `<stdbool.h>`; the initial harness selected
regression boot mode, which intentionally omits the shell. An explicit graphics
fixture replaced that mode. Both were corrected before the passing matrix. Later review deduplicated key
releases on disconnect and serialized notification state under IRQ exclusion.
The initial full aggregate invocation passed Phase 8E and the complete Phase 8D
chain, then failed linking the console host harness because its new
`graphics_active` dependency lacked a mock. The harness now models the graphics
gate and adds production renderer tests. Remaining console/USB checks are
resumed independently in `regression-tail.log` and `regression-tail.json`.
The original failed runner summary is retained; completed sub-suites and a fresh
final graphics matrix provide acceptance, rather than relabeling that failed
invocation as successful.
Exploratory output under `phase8f-dev` is not final acceptance evidence.

## Remaining limits

Physical graphics/mouse portability is **unverified**. Acceptance is restricted
to the measured single-vCPU QEMU scope. There is no GPU driver, acceleration,
atomic full-frame swap, vertical synchronization, generic HID report-descriptor
parser, wheel support, blocking input syscall or complete held-key snapshot on
overflow. PS/2 is terminal-only; graphics mode requires USB keyboard input.
Multiple keyboards lack per-device identities in this event ABI, and one boot
interface is configured per physical device. Composite keyboard/mouse dual
function support is not claimed. The demo
polls events and deliberately uses tiles within the existing memory budget.
Full earlier Phase 8A/8B and unrelated peripheral suites are not implied by
the configured regression chain. No physical storage operation was performed.
No Phase 8G, Phase 9A, compositor, window manager, Aero or Chroma was started.

See [audit](phase8f-graphics-input-audit.md), [design](phase8f-design.md),
[native API](native-graphics-api.md) and [final acceptance](phase8f-final-acceptance.md).

## Final evidence reconciliation

Final `Phase8F.ps1 -SkipRegression -EvidenceName phase8f-final` exited 0.
All three final graphics profiles pass 34 framebuffer verifications each,
including exact prompt glyphs after normal/fault/forced cleanup. Source and
artifact hashes match the accepted snapshot. The ordinary kernel also passes
at 128 MiB with PMM 31234/31234, while rejecting the force fixture with native
status 12. Its repeated graphics, mouse/buttons, disconnect, fault and terminal
checks are real ordinary-kernel tests, not inferred from the fixture build.

Phase 8D's full configured regression runner passes with
`fullRegressionExecuted=true`, with memory PMM pairs 14974/14974,
31325/31325 and 64027/64027. Phase 8E's 44 host cases and final native matrix
pass under `phase8e-8f`; its PMM pairs are 14952/14952, 31303/31303 and
64005/64005, with 466 created/terminated/reaped processes per profile.
Console and USB continuation passes under `phase8f/regression-tail.json`,
including INTx, MSI, MSI-X and a hub keyboard hotplug session. The initial
aggregate `phase8f/runner-summary.json` remains FAIL for the corrected host
link seam. It is not claimed as a successful full invocation. The final skip
run remains `fullRegressionExecuted=false`; it is supported by the separately
completed regression chain and tail, rather than claimed to rerun them.

Aggregate acceptance is `build/verification/phase8f-final/final-acceptance.json`.
Original and final graphics evidence, the failed invocation and its repaired
continuation remain separate. The restored ordinary ISO passes ELF/archive
inspection with all 13 records, and its map contains neither the force worker
nor isolated SXFS/writer symbols. PowerShell parsing and git diff --check pass.
The runnable graphics ISO is retained separately under `phase8f-ordinary`;
its application is still independently compiled and VFS-loaded.

Lossless PNG copies below come from the final QMP PPM captures. The raw frames
and sampled RGB/glyph assertions remain beside the per-RAM JSON evidence.

![Native Ring 3 drawing and initial cursor](assets/phase8f-drawing.png)

![Moved cursor with a held mouse button](assets/phase8f-button.png)

![Restored retained terminal](assets/phase8f-terminal.png)
