# Framebuffer console performance comparison

The renderer no longer reads or copies framebuffer memory during scrolling.
Measured QEMU improvement is substantial for scrolling workloads; physical
hardware performance remains unaccepted until the supplied image is tested.
This report distinguishes byte traffic (deterministic) from timing estimates
(environment-dependent).

The source audit in `console-investigation.md` identified volatile byte-wise
uncached framebuffer scrolling, cell clear-plus-foreground painting, repeated
font searches and exact-width double advances. The new renderer retains the
verified UC mapping, records text in RAM, compares dirty cells and glyph pixels,
and uses aligned native-width stores. No PAT/MTRR or graphics driver change.

The primary comparison uses **sequential** before/after UEFI runs on the same
host after other QEMU tests finished: QEMU 11.0.50, q35, TCG, one CPU, 128 MiB,
the same EDK2 firmware pair, VGA, 1280x800 RGB32, pitch 5120, 106x50 console
cells, serial-to-file, normal shell and the same deterministic benchmark.
Baseline source is pinned to Git `5b8e3860984e77e31b7c2e2e08b509924b5295c3`
and instrumented in an isolated build by `tests/ConsoleBaseline.ps1`. Both use
the final worker/syscall workload and serialized TSC boundaries plus sfence.
PIT-latch calibration estimates TSC Hz without changing timer ownership/mode.
Elapsed ms below derive from those calibrated estimates; raw TSC values and
complete QEMU commands are in `build/verification/console/comparison.json`.
Host command wall time, including typing/result serial output, is recorded
separately in each `result.json` and is not confused with rendering time.

| Workload | Before ms | After ms | Before framebuffer writes | After framebuffer writes | Before framebuffer reads | After reads |
|---|---:|---:|---:|---:|---:|---:|
| 1,000 characters | 8.834 | 3.770 | 1,011,088 | 243,088 | 0 | 0 |
| 10,000 characters | 962.787 | 28.471 | 194,430,256 | 1,304,944 | 180,633,600 | 0 |
| 100 full-width lines | 3,061.889 | 37.855 | 629,208,272 | 1,736,864 | 606,126,080 | 0 |
| Navigate through 2,000 retained rows | unsupported | 728.817 | N/A | 18,669,952 | N/A | 0 |
| Fully dirty viewport | 22.572 | 25.861 | 4,096,000 | 4,070,400 | 0 | 0 |
| One character (`X`) | 0.033 | 0.033 | 976 | 208 | 0 | 0 |
| Sustained kernel TTY diagnostics (2,000 lines) | 79,683.465 | 1,328.122 | 16,397,539,776 | 19,497,392 | 15,859,630,080 | 0 |

The first six cases time the framebuffer path without serial mirroring. The
sustained case uses actual `tty_write`, including the existing serial mirror.
QEMU serial-to-file is faster than a physical 115200-baud UART; its ratio
must not be applied to an attached physical UART. The deterministic line
pattern shares many characters between rows, deliberately exposing redundant
updates. Random, wholly different rows require more writes. These ratios are
workload-specific: about **33.8x** faster for 10,000 characters, **80.9x** for
100 full-width lines, and **60.0x** for the sustained patterned TTY case in
these QEMU runs. Correct delayed wrapping removes the original extra blank
row/scroll on exact-width newline, contributing to the line-workload gain.

The single-character timing is unchanged at the displayed precision, despite
79% less byte traffic. A fully dirty viewport is about **14.6% slower in QEMU**:
it performs cell/glyph traversal rather than the baseline's simple black
fill. This is a real limitation, not hidden by the other gains. Normal output
avoids that full invalidation. The baseline full-dirty proxy clears the entire
aperture; the new explicit redraw covers the text-cell viewport (1272x800),
excluding the already-black 8-pixel right margin. Its 25,600-byte difference
is that margin, not a claimed glyph-content optimization. History navigation
has no pre-change equivalent: the unsupported baseline no-op is not reported
as a valid performance number.

| Workload | Before full copies/clears | After full cell redraws | After dirty-row passes | After changed cells processed |
|---|---:|---:|---:|---:|
| 1,000 characters | 0 | 0 | 10 | 1,000 |
| 10,000 characters | 45 | 0 | 51 | 5,370 |
| 100 full-width lines | 151 | 0 | 2,548 | 7,693 |
| 2,000-row navigation | unsupported | 0 | 97,600 | 97,810 |
| Fully dirty viewport | 1 | 1 | 50 | 5,300 |
| One character | 0 | 0 | 1 | 1 |
| Sustained diagnostics | 3,951 | 0 | 95,648 | 100,793 |

Counters count actual volatile framebuffer store/read bytes, not allocations
or RAM model accesses. Metrics reset after each case's setup/clear. A full
cell redraw processes all viewport cells in a flush; dirty-row/cell counters
count actual changed-cell processing, while the pixel comparison can still
skip unchanged colors. Baseline row/cell counters count immediate glyph draw
calls because it has no dirty model; they are retained in JSON but are not
misrepresented as comparable dirty-row tracking.

`reserved_bytes` is **896,000 bytes** for this mode, plus less than 256 bytes
of small scalar/metric/lock state. The pre-change cursor state was 16 bytes
and had no retained history. The optional benchmark worker temporarily owns
the existing 65,536-byte guarded stack and is reaped. The exact formula and
worst-case budget are documented in `console-architecture.md`.

No dropped/reordered output was observed in the dedicated tests. Benchmark
input counts equal 1,000, 10,000, 10,700, 1 and 214,000 respectively; history
navigation records zero new output. Keyboard dropped count is zero. Host
tests check character order, wrap boundaries, retained rows after concurrent
writers and pixel equivalence against forced redraw. QEMU checks actual
framebuffer navigation and subsequent normal shell commands. The benchmark
does not contain an independent hardware character-loss sensor; physical
acceptance must verify the photographed deterministic records.

Reproduce the baseline with `tests/ConsoleBaseline.ps1`, build an ordinary
buffered image, then run `tests/ConsoleQemu.ps1 -Uefi -Baseline -BenchmarkOnly`
against `baseline-final.iso` and a separate `-Uefi -BenchmarkOnly` capture
against the buffered ISO. Use the `-Iso` and `-Tag` arguments to keep both
artifacts/evidence distinct. Run them sequentially. `tests/console_report.py`
checks matching dimensions/input counts and generates the table/JSON. Full
navigation tests omit `-BenchmarkOnly`; `-Usb` disables PS/2 to prove HID,
and `-NoSerial` proves COM1-independent rendering. `-RawImage` attaches the
final physical image read-only and asserts zero boot-medium write statistics.

The final non-destructive physical artifact is:

`build/physical-console-20261009-200452/seyrix-console-validation-x64-uefi.img`

Bytes: **134,217,728**. SHA-256:

`2A3001656F7E952F075C44E72F52F0433F4E02FEF7132DE8AADAF9724F86CAD7`

Its manifest and checksum sidecar are beside the image. Exact boot, command,
keyboard and timing-collection steps are in `physical-console-validation.md`.
QEMU validated this exact raw image with USB input and COM1 absent; both
captures recorded zero boot-medium guest writes. No physical boot or timing
has occurred. Physical acceptance remains pending, and no disk authorization
policy or Phase7D destructive acceptance image was changed.
