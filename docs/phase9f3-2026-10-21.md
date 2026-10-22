# Seyrix Phase 9F.3 — System-Wide Performance and QEMU vCPU Investigation

**Status: MATCHED MATRICES COMPLETE; REPORTED EFFECT NOT REPRODUCED.** The
user-confirmed live QEMU session was already closed before isolated runs.
Matched keyboard, CPU-execution, Aero presentation, and resize comparisons at
1/2/4 vCPUs under TCG and WHPX are complete. None reproduces the reported
1-to-4-vCPU improvement. The user confirmed that the manual 1/2/4-vCPU runs used
WHPX, so the matched WHPX results directly cover that accelerator. The exact
QEMU settings and continuous visual workload remain unconfirmed. The unrelated
QEMU process PID 26136 was idle during preparation and excluded.

Date: 2026-10-21.

Implementation commit: `5024dd7` (`perf: add controlled QEMU vCPU investigation`).

## 1. User observation and current conclusion

The user reports that Seyrix looks like a slideshow at 1 QEMU vCPU, improves
substantially at 2, and is fast and responsive at 4. The matched host-keyboard
and Aero launch workloads below do not reproduce that scaling. Input timings
stay nearly flat at all three counts. The Aero stable-frame timing is also
nearly flat within each accelerator; WHPX is faster than TCG at every tested
count, but neither accelerator improves materially from 1 to 4 vCPUs.

The guest does not have verified SMP support. QEMU exposes the requested CPU
objects, but complete GDB snapshots at the shell and during Aero show only
CPU#0 in Seyrix kernel text; all additional vCPUs remain halted at a low address
outside the kernel ELF load segments. No AP startup path or Limine SMP request
is used. Guest-kernel parallel execution therefore does not explain the
measured workloads. The manual result remains unexplained because its exact
QEMU settings and continuous visual workload were not captured. Since the user
confirmed WHPX, the controlled WHPX results rule out an accelerator switch as
the cause of the reported difference between their 1/2/4-vCPU runs.

The launcher default remains 1 vCPU. No kernel SMP changes or speculative
performance fix were made.

## 2. Controlled shell input matrix

The same Info-level `build/seyrix.iso` was used for every run. Configuration:
QEMU 11.0.50, BIOS, q35 with i8042 disabled, 128 MiB, explicit `-accel tcg` or
`-accel whpx`, GTK display, serial stdio, xHCI, USB keyboard and mouse. The
host is an AMD Ryzen 9 5900X with 12 physical cores and 24 logical processors.
The Windows host reports these counts through `Win32_Processor`. The
Windows scan-code input path sent 24 individual characters to the shell. Each
sample measures host key injection until the character was observed in serial,
using QPC and a 1 ms serial observer. These measurements include host input,
QEMU/USB handling, guest processing, UART output, and observer polling; they are
not guest-only latency or screen-scanout time.

| Accelerator | vCPUs | Median (ms) | p95 (ms) | Maximum (ms) | Keyboard drops |
| --- | ---: | ---: | ---: | ---: | ---: |
| TCG | 1 | 21.314 | 21.461 | 21.599 | 0 |
| TCG | 2 | 21.278 | 21.454 | 21.509 | 0 |
| TCG | 4 | 21.316 | 21.458 | 21.585 | 0 |
| WHPX | 1 | 21.269 | 21.387 | 22.030 | 0 |
| WHPX | 2 | 21.293 | 21.382 | 21.492 | 0 |
| WHPX | 4 | 21.329 | 22.140 | 22.216 | 0 |

Each row contains 24 samples, so p95 is near the upper end of the sample set.
The rapid sequential input completed in all six runs. A 700 ms Backspace hold
produced one echo in each tested guest, consistent with the guest's current
repeat behavior. The help command returned to the prompt in about 21 ms. xHCI
statistics showed zero polled events, zero dropped keyboard events, zero
unexpected events, and zero USB errors. ISR counts varied from 276 to 310 and
did not increase with vCPU count.

A separate headless test used the same 128 MiB BIOS/Q35/USB configuration with
serial file capture and QMP key injection. Its host-injection-to-serial median
was similarly flat:

| Accelerator | vCPUs | Median (ms) | p95 (ms) |
| --- | ---: | ---: | ---: |
| TCG | 1 | 32.551 | 35.750 |
| TCG | 2 | 33.047 | 35.442 |
| TCG | 4 | 33.315 | 34.398 |
| WHPX | 1 | 32.206 | 33.785 |
| WHPX | 2 | 32.515 | 34.412 |
| WHPX | 4 | 32.773 | 34.548 |

QMP keyboard timing includes QMP command delivery and serial-file observation,
so it should only be compared within that headless matrix. Those timings also
use a different input and serial path than the GTK/Win32 scan-code matrix above.
Idle QEMU process CPU time was 0% in the headless samples. GUI idle samples were
between 0% and 2.5% of one logical CPU.

A second visible-GTK matrix used Win32 scan-code injection, serial-file capture,
and QMP mouse events. Each keyboard row contains 24 samples. These values are
not directly comparable to the earlier serial-stdio or headless-QMP rows:

| Accelerator | vCPUs | Key median (ms) | Key p95 (ms) | Help prompt (ms) | 100 mouse events (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| TCG | 1 | 27.909 | 28.675 | 28.846 | 49.2 |
| TCG | 2 | 28.060 | 29.362 | 28.816 | 49.0 |
| TCG | 4 | 28.485 | 29.271 | 28.766 | 50.9 |
| WHPX | 1 | 28.659 | 29.149 | 29.722 | 52.3 |
| WHPX | 2 | 28.536 | 28.918 | 28.639 | 53.0 |
| WHPX | 4 | 28.373 | 29.347 | 28.955 | 52.7 |

All six visible-GTK runs passed rapid sequential typing. Each had zero keyboard
drops, polled USB events, unexpected USB events, and USB errors. The help command
and 100-event mouse burst show no material count-based change. Mouse burst CPU
sampling is coarse and the elapsed time is quantized; it is not a frame-rate
measurement.

## 3. QEMU vCPUs versus guest CPU execution

QMP `query-cpus-fast` returned the configured number of QEMU CPU objects, each
with a distinct host thread ID and core ID. For example, the 4-vCPU runs listed
four QEMU CPU objects. That confirms QEMU created the requested vCPUs; it does
not prove Seyrix started four kernel processors.

The corrected GDB probe follows `qfThreadInfo`/`qsThreadInfo` and samples every
thread while QEMU is stopped at the shell and during Aero. QMP's CPU count and
GDB's thread count matched the requested `-smp` count in all six runs:

| Accelerator | vCPUs | CPU#0 RIP | Additional vCPU RIPs at prompt and during Aero |
| --- | ---: | --- | --- |
| TCG | 1 | `ffffffff800075b6` | — |
| TCG | 2 | `ffffffff800075b6` | CPU#1: `00000000000fd0b1` |
| TCG | 4 | `ffffffff800075b6` | CPU#1–3: `00000000000fd0b1` |
| WHPX | 1 | `ffffffff800075b6` at prompt; `ffffffff80001925` during Aero | — |
| WHPX | 2 | `ffffffff800075b6` | CPU#1: `00000000000fd0b1` |
| WHPX | 4 | `ffffffff800075b6` | CPU#1–3: `00000000000fd0b1` |

The BSP RIP `ffffffff800075b6` is in `arch_idle_wait`
(`kernel/arch/x86_64/irq_state.c`; the map starts the function at
`ffffffff800075b0`). The other sampled CPU#0 RIP, `ffffffff80001925`, is also
inside the high-half kernel image. Every extra vCPU was reported halted at
`00000000000fd0b1` in both snapshots. The kernel ELF PT_LOAD segments span
`ffffffff80000000` through `ffffffff80331b10`, so that low address is outside
the loaded kernel image. QEMU's CPU objects and host thread IDs establish that
the vCPUs were created; their GDB state establishes that the extra processors
did not enter Seyrix kernel code in these observed states.

The source supports the conservative conclusion that SMP is not implemented or
verified:

- `kernel/include/seyrix/arch.h` describes early boot as single-CPU.
- `LIMINE_SMP_REQUEST` and `LIMINE_MP_REQUEST` occur only as definitions in
  `kernel/include/third_party/limine.h`; the kernel does not issue either
  request or install an AP callback.
- `kernel/scheduler/scheduler.c` has global `threads[]` and `current` state and
  asserts exactly one running thread.
- `kernel/include/seyrix/pmm.h` requires a shared lock before SMP use, while
  `kernel/include/seyrix/vmm.h` limits mapping operations to one CPU and says
  SMP needs locks and TLB shootdowns. `sync.h` describes its atomic flag as
  future SMP support.
- `kernel/arch/x86_64/lapic.c` identifies the BSP, and
  `kernel/arch/x86_64/ioapic.c` routes device interrupts to that BSP APIC ID.

No test here establishes guest parallel execution on CPU#1 or above. Starting
QEMU with `-smp 2` or `-smp 4` must not be treated as evidence of SMP support.

## 4. Root-cause status

The GTK Aero workload measured host-observed time from clicking the dock entry
until the first stable complete screenshot, while injecting cursor movement
during presentation. It is a startup/presentation timing, not continuous FPS or
panel scanout. Default TCG results were:

| TCG mode | vCPUs | Stable complete window (ms) | QEMU CPU time (s) | Resize result |
| --- | ---: | ---: | ---: | --- |
| default | 1 | 521.337 | 0.4844 | all 3 passed |
| default | 2 | 518.473; repeat 512.596 | 0.4688; repeat 0.4375 | first resize failed both runs |
| default | 4 | 512.523; repeat 510.439 | 0.4844; repeat 0.4688 | first run failed; repeat passed all 3 |

Default WHPX results were 230.034 ms / 0.2031 s at 1 vCPU, 230.351 ms /
0.1406 s at 2, and 226.973 ms / 0.1875 s at 4; all three resize sequences
passed. WHPX completed this measured startup workload about 2.2 times faster
than TCG, but neither accelerator showed a meaningful 1-to-4-vCPU improvement.

Fixed-vCPU TCG controls also changed QEMU's TCG thread mode. At 2 vCPUs,
`thread=single` took 517.477 ms and `thread=multi` took 511.294 ms. At 4,
`thread=single` took 518.058 ms; `thread=multi` took 510.995 ms and 515.096 ms
on repeat. Resize failures varied between otherwise identical runs. The small,
inconsistent timing differences and repeat failures do not establish TCG thread
mode or resize handling as the cause of the reported effect.

The evidence narrows, but does not identify, the cause:

- **Guest SMP/CPU initialization:** extra vCPUs exist in QEMU but remained
  halted outside the loaded kernel in every GDB snapshot. Guest kernel
  parallelism is not supported by this evidence.
- **Keyboard interrupt delivery:** xHCI input used interrupts with no polling,
  drops, unexpected events, or USB errors, and its response times stayed flat.
  This argues against keyboard IRQ delivery as the cause; it does not measure
  every timer or display interrupt path.
- **WHPX versus TCG:** WHPX was materially faster for the measured Aero startup
  regardless of vCPU count. That can explain an accelerator-to-accelerator
  difference. The user confirmed that all manual 1/2/4-vCPU runs used WHPX, and
  the matched WHPX input and Aero tests remained flat across those counts, so
  switching accelerators does not explain the reported count-based difference.
- **WHPX/QEMU host scheduling:** WHPX launch-to-presentation QEMU process CPU
  time was 0.2031, 0.1406, and 0.1875 seconds at 1, 2, and 4 vCPUs; input and
  presentation times stayed flat. This supplies no evidence that adding WHPX
  vCPUs improved host scheduling for these workloads. Per-thread scheduler
  activity was not traced, so a different sustained workload is not ruled out.
- **TCG execution mode:** QEMU documents MTTCG as running vCPUs on separate host
  threads where supported, while single-thread TCG uses round-robin execution
  ([QEMU MTTCG design](https://www.qemu.org/docs/master/devel/multi-thread-tcg.html),
  [QEMU command-line reference](https://www.qemu.org/docs/master/system/qemu-manpage.html)).
  Fixed-vCPU TCG controls showed no large or repeatable benefit, but these
  controls do not test WHPX scheduling and do not explain the manual WHPX runs.
- **Other workload/display causes:** a sustained animation or frame-pacing
  measurement and the exact manual command line were not captured. Those remain
  the main gaps before attributing the subjective visual difference.

The tested QEMU version was 11.0.50 (`v11.0.0-12631-g54e84cdc7a`) on an AMD
Ryzen 9 5900X with 12 physical and 24 logical processors. The unrelated PID
26136 was not used as a test subject.

## 5. Build freshness and launcher controls

Before adding the identity guard, `Build-Phase9A.ps1 -LogLevel Info` rebuilt the
canonical ISO byte-for-byte from the preserved baseline. The baseline hashes
were:

| Artifact | SHA-256 |
| --- | --- |
| `seyrix.iso` | `22e97e6e052fc78ad6d6472901458d6e386e036634198a5b9ad14dc7d9bf6fb7` |
| `seyrix-kernel.elf` | `49065060aba03963f8f9d89694f38f87e6c194c41d189ada065e6db4f58cb75d` |
| `initramfs.sxr` | `206ba454568c4acdcd04e8c3622676b6ad4e5ac2bcb977d54334d25a1ed4c129` |
| `aerocomp.elf` | `9e2e7ceb146fb63489f4e99a0181ea64fd5979021ac2daa97413f2f31dee4b7b` |
| `aero-ui-demo.elf` | `ffb77b64e6ce2e3eafa8f1133bf039f33818dfef0cd5ca1b3d68e2f1616aa14c` |

After the target QEMU session was confirmed closed, the Info image was rebuilt
at the canonical `build/seyrix.iso` path. The first rebuild preserved the ISO
hash but failed while replacing the build manifest: this PowerShell/.NET runtime
rejected the null backup path passed to `[IO.File]::Replace`. `scripts/Common.ps1`
now supplies a unique backup path and removes the backup after a successful
replace. A subsequent Info rebuild and `Assert-Phase9ABuildIdentity` passed; the
ISO SHA-256 remained the baseline value above. No boot-image content changed in
this fix.

The build script writes `build/seyrix.iso.build.json` with the log level, source
revision and fingerprint, Limine revision, and hashes for the ISO and its key
inputs. `Run-Aero.ps1` checks the manifest and current source/artifact hashes
before launch; it requires an Info build. It accepts `-Vcpus 1`, `-Vcpus 2`, or
`-Vcpus 4`, while preserving the default of 1.

The new `tests/phase9f3_smp.py` records QMP CPU inventory, complete GDB thread
enumeration and per-thread RIPs at the shell prompt and during Aero compositor
activity, serial keyboard response, USB counters, and coarse QEMU process CPU
time. `tests/phase9f_launch.py` accepts an optional vCPU count and `none`/`gtk`
display mode for matched Aero launch, presentation, and resize runs. Omitted
arguments preserve its one-vCPU, headless behavior. It also records aggregate
QEMU process CPU time during launch-to-stable-presentation.

## 6. Tests and preserved evidence

- `Build-Phase9A.ps1 -LogLevel Info` — PASS after the manifest replacement fix;
  canonical ISO hash matches the preserved baseline.
- `Assert-Phase9ABuildIdentity -RequiredLogLevel Info` — PASS after the rebuild.
- PowerShell parser — PASS for `scripts/Run-Aero.ps1` and
  `scripts/Build-Phase9A.ps1`.
- Python AST syntax checks — PASS for `tests/phase9f3_smp.py`,
  `tests/phase9f_launch.py`, and `tests/phase9f_windows.py`.
- Matched visible-GTK/Win32 input matrix — all 6 TCG/WHPX and 1/2/4-vCPU runs
  PASS; evidence under
  `build/verification/phase9f3/manual-vcpu-20261021/smp-input-matrix/`.
- Matched per-vCPU GDB execution matrix — all 6 runs PASS; evidence under
  `build/verification/phase9f3/manual-vcpu-20261021/smp-execution-matrix/`
  and `smp-execution3/tcg-1/`.
- Matched Aero startup/presentation/resize runs — TCG and WHPX at 1/2/4 vCPUs,
  plus fixed-vCPU TCG single/multi thread controls. Each reached a complete
  initial Aero frame; some resize runs failed intermittently as detailed above.
  Evidence is under
  `build/verification/phase9f3/manual-vcpu-20261021/launch*/`.
- `git diff --check` — PASS after the report update.
- Final Python AST syntax checks, PowerShell parsing, and
  `Assert-Phase9ABuildIdentity -RequiredLogLevel Info` — PASS.

Failed exploratory input-method attempts and the TCG run that overlapped the
live QEMU window are excluded from the matched matrices but remain in the
evidence tree. The user later confirmed the target session had already closed;
the unrelated idle PID 26136 was left untouched. The Phase 9F.2 report is
preserved in commit `766f337`.

No full regression suite was rerun. No physical disk was attached or modified.

## 7. Manual verification

The user-reported manual comparison was slideshow-like at 1 vCPU, substantially
better at 2, and responsive at 4; the user confirmed these runs used WHPX. A
separate live TCG/8-vCPU window was mentioned, but it closed before capture and
was not matched to the WHPX 1/2/4 runs. The controlled WHPX matrices in this
report do not reproduce the step change.
The explicit launcher commands for a repeatable comparison are:

```powershell
.\scripts\Run-Aero.ps1 -Accel whpx -Vcpus 1
.\scripts\Run-Aero.ps1 -Accel whpx -Vcpus 2
.\scripts\Run-Aero.ps1 -Accel whpx -Vcpus 4
```

Record the complete QEMU command line and reproduce the same sustained visual
workload from the manual runs. The current Aero UI Demo matrix covers initial
presentation, cursor movement, and resizing, but not continuous animation or
frame pacing. TCG remains a useful cross-accelerator control. Do not infer SMP
safety from boot success. Keep 1 vCPU as the default unless separate evidence
establishes both a cause for the performance change and safe guest behavior at
higher vCPU counts.
