# Phase 8F final acceptance

Date: 2026-10-11. **Status: COMPLETE for bounded single-vCPU QEMU acceptance.**

| Criterion | Status | Evidence |
| --- | --- | --- |
| Existing graphics/input audited | PASS | Preimplementation source audit and design |
| Safe display ownership/presentation | PASS | Production host checks and native foreign-process/token/buffer rejection |
| Native Ring 3 rendering | PASS | Independent ELF through VFS; sampled framebuffer RGB |
| Mouse motion/buttons | PASS | Three RAM profiles; moved/erased cursor, all three buttons and disconnect |
| Keyboard and terminal restoration | PASS | USB Q, repeated sessions, fault and forced termination |
| QEMU and relevant regressions | PASS | Final source-matching graphics matrix, ordinary kernel, complete Phase8D chain, Phase8E native/host and repaired console/USB tail |
| Isolation, cleanup and storage protection | PASS | Exact graphics/process/memory recovery, RO/NX/isolation regressions, physical writer refusal, protected virtual storage and BIOS/UEFI power |

Graphics PMM pairs are 14883/14883, 31234/31234 and 63936/63936.
Every profile creates, terminates and reaps 13 processes, completes 12 waits,
contains one fault and finishes with zero process slots, open handles and
invariant failures. Four kernel threads remain with xHCI topology enabled.
PPM captures prove visual changes independently of serial markers.

The full runner records source/artifact hashes and preserves earlier evidence.
Final graphics confirmation exited 0, with 34 verified frames per RAM profile.
The ordinary kernel passes at 128 MiB with PMM 31234/31234, including rejection
of the isolated force fixture. Exact dollar-prompt glyphs and terminal palette
verify restoration after normal exit, user fault and forced termination.

The initial aggregate invocation completed Phase8E and the full Phase8D chain,
then failed linking the console host harness because a graphics-state mock was
missing. That harness is repaired and now exercises production graphics gating,
clipping, conversion and restoration at 16/24/32 bpp. Console and USB tail
checks pass independently under `phase8f/regression-tail.json`. The original
aggregate FAIL is preserved. The final skip runner's regression flag remains
false; acceptance combines its source-matching graphics results with the
separately completed configured regression chain and repaired tail.

Phase8D memory PMM pairs are 14974/14974, 31325/31325 and 64027/64027.
Phase8E native pairs are 14952/14952, 31303/31303 and 64005/64005.
Source/artifact hashes match, modified PowerShell scripts parse, ordinary
ELF/archive inspection passes all 13 records, and no fixture/isolated writer
symbols appear in its map. Machine-readable reconciliation is
`build/verification/phase8f-final/final-acceptance.json`. Physical graphics/mouse portability remains unverified.
See [the engineering report](phase8f-report.md) for exact scope and limitations.

## Physical functionality and latency optimization update — 2026-10-11

The user confirms native Ring 3 graphics on real UEFI hardware: USB movement,
software cursor, mouse buttons, clean Q exit and restored shell. Earlier physical
portability statements above describe the historical QEMU acceptance run.

Physical latency remains **PENDING**. The supplied approximately 76 ms maximum
event age and 20 ms maximum frame time use delivered-PIT timing and do not prove
accurate mouse-to-screen latency. The new bounded graphics wakeup request and
validated diagnostic clock require another physical run. Under 20 ms typical
and under 10 ms aspirational targets are not accepted without physical evidence.

The [latency optimization report](phase8f-latency-optimization.md) records confirmed
mechanisms, implemented changes, separate before/after evidence, measurement
limits, exact retest procedure and remaining uncertainties. Its reconciled
acceptance manifest is `build/verification/phase8f-optimization/acceptance.json`.
No storage write authorization changes, physical disk writes, Phase 8G or 9A work
are included. Historical acceptance results and image evidence remain preserved.

Optimization QEMU acceptance: **PASS**, combining the sequential source-matching
fixture/ordinary 64/128/256 MiB matrices, loaded graphics, scheduler stress,
USB INTx/MSI/MSI-X/hub hotplug and UEFI raw USB boot. Archive inspection passes
with the graphics-specific 14-record profile. Its initial missing-flag failure
and corrected final reconciliation logs are both retained. Ordinary graphics PMM
pairs are 14872/14872, 31223/31223 and 63925/63925, with zero final process slots,
open handles and invariant failures. Physical latency acceptance remains PENDING.

Delivered image SHA256:
`96B21EE449DB5B64ACF71B00AD8CED722050A2ECC180D164D95B5B8CD43EEC66`.
The image is `build/seyrix-usb.img`; its exact 134,217,728 bytes match the
reconciled manifest and preserved physical payload.
