# Seyrix Phase 9F.3 — System-Wide Performance and QEMU vCPU Investigation

**Status: INVESTIGATION IN PROGRESS.** Matched shell and input measurements do
not reproduce the reported vCPU scaling. The matched Aero window/render matrix
is pending until the live TCG/8-vCPU QEMU session closes. Manual acceptance is
also pending.

Date: 2026-10-21.

Implementation commit: `5024dd7` (`perf: add controlled QEMU vCPU investigation`).

## 1. User observation and current conclusion

The user reports that Seyrix looks like a slideshow at 1 QEMU vCPU, improves
substantially at 2, and is fast and responsive at 4. This is important evidence,
but it was not reproduced by the controlled shell and keyboard workload below.
That workload stayed near 21.3 ms per host-injected keystroke for both TCG and
WHPX at 1, 2, and 4 vCPUs. A separate headless QMP keyboard workload stayed
near 32–33 ms. The vCPU count therefore did not materially change those
measurements.

The guest does not have verified SMP support. QEMU exposes one, two, or four
vCPU objects, but the guest trace only exposes CPU#0 executing Seyrix kernel
code. No AP startup path or Limine SMP request is used. The available evidence
does not establish why the user's manual experience changes with vCPU count.
The Aero window/render comparison is still required before drawing conclusions
about the GUI workload.

The launcher default remains 1 vCPU. No kernel SMP changes or speculative
performance fix were made.

## 2. Controlled shell input matrix

The same Info-level `build/seyrix.iso` was used for every run. Configuration:
QEMU 11.0.50, BIOS, q35 with i8042 disabled, 128 MiB, explicit `-accel tcg` or
`-accel whpx`, GTK display, serial stdio, xHCI, USB keyboard and mouse. The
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
so it should only be compared within that headless matrix. Idle QEMU process CPU
time was 0% in the headless samples. GUI idle samples were between 0% and 2.5%
of one logical CPU. A 100-event QMP mouse burst used roughly one logical CPU
across vCPU counts; process-time sampling was quantized and is coarse for these
short bursts.

## 3. QEMU vCPUs versus guest CPU execution

QMP `query-cpus-fast` returned the configured number of QEMU CPU objects, each
with a distinct host thread ID and core ID. For example, the 4-vCPU runs listed
four QEMU CPU objects. That confirms QEMU created the requested vCPUs; it does
not prove Seyrix started four kernel processors.

QEMU's GDB target reported only `CPU#0` in `qfThreadInfo` for the matched shell
runs. At the shell prompt, its RIP was `ffffffff800075b6`, inside
`arch_idle_wait` (`kernel/arch/x86_64/irq_state.c`; the built map places the
function at `ffffffff800075b0`). TCG reported the CPU halted there; WHPX reported
it running there while idle host CPU usage remained low. I did not obtain a
per-secondary-CPU RIP from QEMU's GDB interface, so this is not a claim that
every secondary vCPU was directly sampled.

The source supports the conservative conclusion that SMP is not implemented or
verified:

- `kernel/include/seyrix/arch.h` describes early boot as single-CPU.
- `LIMINE_SMP_REQUEST` and `LIMINE_MP_REQUEST` occur only as definitions in
  `kernel/include/third_party/limine.h`; the kernel does not issue either
  request or install an AP callback.
- `kernel/scheduler/scheduler.c` has global `threads[]` and `current` state and
  asserts exactly one running thread.
- `kernel/arch/x86_64/lapic.c` identifies the BSP, and
  `kernel/arch/x86_64/ioapic.c` routes device interrupts to that BSP APIC ID.

No test here establishes guest parallel execution on CPU#1 or above. Starting
QEMU with `-smp 2` or `-smp 4` must not be treated as evidence of SMP support.

## 4. Root-cause status

The controlled tests show no material 1/2/4 vCPU difference for shell keyboard
latency under either TCG or WHPX. They also show functioning xHCI interrupt
delivery without polling or dropped keyboard events in the tested Info image.
This makes a vCPU-scaled guest keyboard interrupt storm an unlikely explanation
for the manual observation.

They do not yet isolate GUI rendering, the Windows display path, or host
scheduling during the Aero compositor workload. The Phase 9F.2 single-vCPU
launch measurements are historical controls only; they are not a matched
1/2/4-vCPU comparison. The actual Aero launch/render/resize matrix at each
vCPU count is pending while the user's live TCG/8-vCPU QEMU window remains
open. Root cause remains undetermined until those matched runs finish and the
manual experience can be reconciled with them.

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

The build script now writes `build/seyrix.iso.build.json` with the log level,
source revision and fingerprint, Limine revision, and hashes for the ISO and
its key inputs. `Run-Aero.ps1` checks the manifest and current source/artifact
hashes before launch; it requires an Info build. It now accepts `-Vcpus 1`,
`-Vcpus 2`, or `-Vcpus 4`, while preserving the default of 1. After the live
QEMU window closes, the Info image will be rebuilt once more so the manifest
records the committed source revision and the completed Aero matrix uses that
same canonical image.

The new `tests/phase9f3_smp.py` records QMP CPU inventory, GDB thread/RIP
observations, serial keyboard response, USB counters, and coarse QEMU process
CPU time. The existing `tests/phase9f_launch.py` accepts an optional vCPU count
for matched Aero launch, presentation, and resize runs; omission preserves its
existing one-vCPU behavior.

## 6. Tests and preserved evidence

- `Build-Phase9A.ps1 -LogLevel Info` — PASS before the build-identity change;
  canonical artifact hashes matched the preserved baseline above.
- `Assert-Phase9ABuildIdentity -RequiredLogLevel Info` — PASS against the
  generated manifest and current source fingerprint.
- PowerShell parser — PASS for `scripts/Run-Aero.ps1` and
  `scripts/Build-Phase9A.ps1`.
- Python AST syntax check — PASS for `tests/phase9f3_smp.py` and
  `tests/phase9f_launch.py`.
- `git diff --check` — PASS before commit `5024dd7`.
- Matched WHPX/TCG shell-input runs — PASS, evidence under
  `build/verification/phase9f3/smp/`.
- Matched Aero launch/render/resize matrix for 1/2/4 vCPUs — pending live QEMU
  closure; results will be added here.

Failed exploratory input-method attempts and the later TCG run that overlapped
the live QEMU window are excluded from the comparison. Evidence directories
remain under `build/verification/phase9f3/smp/` for audit. The Phase 9F.2
report is preserved in commit `766f337`.

No full regression suite was rerun. No physical disk was attached or modified.

## 7. Manual verification

After the controlled matrix, manually compare the same Info image and workload
in QEMU at 1, 2, and 4 vCPUs. The explicit launcher commands are:

```powershell
.\scripts\Run-Aero.ps1 -Accel tcg -Vcpus 1
.\scripts\Run-Aero.ps1 -Accel tcg -Vcpus 2
.\scripts\Run-Aero.ps1 -Accel tcg -Vcpus 4
```

Repeat with `-Accel whpx` if that is the observed manual configuration. Compare
shell typing, Aero UI Demo first and stable frame, cursor movement, and resize
behavior. Do not infer SMP safety from boot success. Keep 1 vCPU as the default
unless separate evidence establishes both a cause for the performance change
and safe guest behavior at higher vCPU counts.
