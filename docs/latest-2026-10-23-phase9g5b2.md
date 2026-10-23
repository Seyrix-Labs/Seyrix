# Seyrix Phase 9G.5B.2 — Ownership Gate Refinement and Verification

- **Date:** 2026-10-23
- **Status:** Verifier refined and BIOS TCG workflow completed. **BIOS Phase 9G.5C: NO-GO. UEFI remains blocked.**

## Decision

The verifier now permits only the pinned QEMU pre-vCPU initialization signature, bound to the same run's QMP and raw trace evidence. It rejects every later VirtIO-GPU feature callback, including another `virgl 0`. The complete BIOS run still fails closed: after vCPU release, the trace contains three `virtio_set_status ... val 0` callbacks. Their callers are not identified by this trace, and the pinned QEMU VirtIO-PCI implementation has both status-clear and reset paths that can produce status-zero callbacks. They remain unaccounted device transitions under the ownership policy. Do not proceed to Phase 9G.5C.

## Verifier changes

`tests/phase9g5b_ownership.py` now pins QEMU SHA-256 `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`, version `11.0.50` / `v11.0.0-12631-g54e84cdc7a`, and machine `pc-q35-9.2`. The pre-vCPU exception must match the captured `virtio_set_status ... val 0` then `virtio_gpu_features virgl 0` suffix (plus the one exact APIC initialization write seen in this profile). The run ID, stage, initial QMP SHA, and prelaunch trace SHA bind it to one launch. The signature SHA must equal the raw prelaunch trace file hash in the manifest. The final and diagnostic trace files, raw QMP snapshots, launch argv, firmware/configuration hashes, guest observations, and manifest remain in the evidence bundle.

The verifier checks prelaunch, live, and final QMP VirtIO state and captures periodic runtime samples. Guest features and status must remain empty; both queue descriptor, available, and used addresses and in-flight counts must remain zero; `started` and `vhost-started` must remain false. It rejects post-release VirtIO-GPU feature callbacks, status callbacks, queue notifications, GPU commands/scanout events, and guest writes into VirtIO-GPU BARs. It requires PCI command-register reads/writes to keep Bus Master Enable clear and verifies resource mappings against QMP. Standard VGA BAR0 must have one stable mapping, contain the Limine framebuffer interval, agree with the guest PCI identity, and not overlap VirtIO-GPU BARs.

Firmware BAR probes and resource assignments are kept in the QEMU PCI configuration trace. They are not represented by the diagnostic kernel counters: `pci_config_write_attempts=0` and `active_bar_probe_attempts=0` describe only that diagnostic kernel. The verifier reports traced PCI configuration writes separately and does not claim firmware made zero PCI writes.

Deterministic negative tests cover post-release `virgl 0`, status reset, non-empty feature/status state, configured queues, Bus Master Enable, notifications, GPU commands and BAR writes, BAR overlap, framebuffer movement, VGA mapping movement, missing trace/QMP evidence, mismatched run IDs, replayed evidence, altered QEMU hashes, and a substituted raw prelaunch trace digest.

## Source finding and callback meaning

The pinned QEMU [`virtio-gpu-base.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/display/virtio-gpu-base.c#L268-L295) implements the traced feature callback as a boolean test of the VIRGL feature bit. It proves only that QEMU called the callback with VIRGL clear. It does not, by itself, prove a SeaBIOS, Limine, or Seyrix feature negotiation, queue setup, DMA, scanout change, or ownership transfer.

In the pinned [`virtio.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/virtio/virtio.c#L3020-L3059), reset clears status and calls the device feature callback with an empty feature set. The run's single `virtio_gpu_features virgl 0` is in the independently captured trace while QEMU is still paused in prelaunch; it is preceded by the reset status callback. That placement and source path establish this event as QEMU's pre-vCPU device initialization/reset, not an observed firmware negotiation. Limine and the diagnostic kernel execute only after `cont`; neither produced a later feature callback in this run. QEMU's callback trace carries no caller identity, so the payload alone cannot identify a guest component.

The three later status-zero events are different evidence. QEMU's [`virtio-pci.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/virtio/virtio-pci.c#L1530-L1586) calls `virtio_pci_reset()` when the modern device-status write is zero. Its PCI command-register handler can also call `virtio_set_status()` with `DRIVER_OK` cleared when Bus Master Enable is clear. One observed status callback follows the firmware-era command-register write `0x103` in trace order, consistent with that latter path; the trace does not identify the caller for each callback or prove that all three represent a full reset. The other occurrences are not conclusively attributed. The verifier therefore treats each post-release status callback as an unaccounted transition and rejects the run; it does not relabel them as harmless initialization.

## BIOS evidence

The final workflow run is `eecbd902ab9843048769efa2e7ee9c52`. Its preserved bundle is `build/verification/phase9g5b/run-eecbd902ab9843048769efa2e7ee9c52/`. QEMU ran under single-thread TCG with automatic devices disabled, no host GPU acceleration, and no passthrough. The launch record pins the BIOS firmware and VGA option ROM hashes; the ISO was the isolated read-only ownership diagnostic. The manifest binds all raw evidence files and the saved verdict.

Selected run hashes:

- QEMU binary: `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`
- Diagnostic ISO: `0a25e78827ad37679b95ef5452d9a4362f0026ae346572cd01fce82b778716a8`
- Raw prelaunch trace: `f8b6f508de9568445bdb1b3f74ad2a5b87d2432035a78185545d73923f78d7a5` (also the signature digest)
- Initial QMP snapshot: `bfc3d8a041e14aa2bc284a0936d37bd28bd02cc5a82423780a7fe67db9e4122b`
- Diagnostic/full QEMU trace: `20867255f6d74f468d2807dde52fab297640074a83864b02a75d5707e311ef90`

The BIOS run's QMP initial, live, and final snapshots match the run ID. Forty-seven runtime samples were recorded. All sampled snapshots report empty guest features and device status, no active device or vhost backend, and two queues whose ring addresses are zero. The trace contains one feature callback total (the allowed pre-vCPU callback), no GPU command or queue notification events, and no guest MMIO write in the assigned VirtIO-GPU BAR ranges. The traced Command register value `0x103` has Bus Master Enable clear; all observed Command reads/writes were checked for that bit.

QMP and guest enumeration agree on Standard VGA at `0000:00:02.0` (`1234:1111`) and VirtIO-GPU at `0000:00:03.0`. Final VGA BAR0 is `[0xfd000000, 0xfe000000)`. Limine reports the 1280×800×32 framebuffer at `0xfd000000`, 4,096,000 bytes, ending at `0xfd3e8000`, inside that 16 MiB aperture. VirtIO-GPU BAR1 (`0xfebf1000` + 4 KiB) and BAR4 (`0xfe000000` + 16 KiB) do not overlap it. The mapping trace adds VGA BAR0 once and does not remove it; after BIOS resource assignment it remains mapped through the diagnostic stop. The initial QMP snapshot is pre-assignment, so the evidence does not claim that an assigned physical aperture exists before firmware assigns resources. Continuous visual output was not measured.

The PCI configuration trace contains 19 VirtIO-GPU config writes, including BAR probes/assignments and the Command register write. Those are QEMU-traced guest PCI transactions; the trace does not assign every write to SeaBIOS versus another guest component. Separately, the diagnostic reports zero PCI-write attempts and zero active BAR probes. Neither fact is a claim that firmware performed zero writes.

## Instrumentation limits and remaining uncertainty

This QEMU build has no generic PCI DMA transaction trace. The workflow checks Bus Master Enable, negotiated features/status, queue addresses and in-flight elements, GPU BAR writes, notifications, and GPU command events as DMA-path prerequisites. It cannot directly observe or prove the absence of every DMA transaction from missing trace events. QMP is sampled periodically rather than atomically at every guest instruction; short-lived state between samples is a residual limitation, while trace events provide additional transition coverage. The status trace does not expose the caller or a call stack. These limits prevent a passing ownership verdict while post-release status-zero events remain unexplained.

The VGA evidence establishes independent Standard VGA ownership from firmware resource assignment through the diagnostic observation, with no observed BAR0 movement/removal or VirtIO overlap. It does not establish a framebuffer mapping before PCI resource assignment or continuous display output. No UEFI boot was attempted; GOP ownership and OVMF VirtIO-GPU behavior remain separate blockers.

## Verification and recommendation

- `python -m py_compile tests/phase9g5b_ownership.py tests/phase9g5b_ownership_test.py` — passed.
- `python tests/phase9g5b_ownership_test.py` — 34 tests passed, including the new raw trace digest test.
- `scripts/Phase9G5B.ps1 -TimeoutSeconds 90` — complete BIOS TCG workflow ran, preserved the bundle, and independently reverified a `REJECTED` verdict. Its exit code was 1 by design because the ownership gate rejected the three post-release status-zero callbacks.

**BIOS Phase 9G.5C recommendation: NO-GO.** Keep the gate closed until the post-release status-zero events are attributed or the trace is extended to distinguish the PCI-command status-clear path from actual reset/status writes, and the remaining safety invariants are established without relying on absent DMA trace events. Do not generalize the pre-vCPU exception to post-release events. **UEFI remains blocked** pending separate GOP ownership and firmware VirtIO-GPU evidence. No production VirtIO-GPU driver activation, Aero integration, physical GPU/disk access, or PCI passthrough was performed.
