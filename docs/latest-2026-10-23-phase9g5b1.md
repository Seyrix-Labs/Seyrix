# Seyrix Phase 9G.5B.1 — VirtIO-GPU Firmware Interaction Investigation

**Date:** 2026-10-23  
**Status:** Investigation complete. **Phase 9G.5C remains NO-GO.**  
**Scope:** Read-only source review and non-destructive QEMU TCG tracing. No physical devices, disks, passthrough, production GPU activation, or Aero changes.

## Finding

The `virtio_gpu_features virgl 0` event came from **QEMU's VirtIO-GPU reset during device initialization**, before SeaBIOS, Limine, or the Seyrix kernel executed. On the pinned QEMU build, the GPU `set_features` callback only emits this trace with the VIRGL bit's boolean value. QEMU's generic `virtio_reset()` clears the feature bitmap and calls that callback with zero features; modern PCI feature-register writes also reach the callback. The event therefore says that the callback ran with VIRGL clear. By itself, it does not establish firmware feature negotiation, queue setup, DMA, scanout activity, or framebuffer ownership. See QEMU [`virtio-gpu-base.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/display/virtio-gpu-base.c#L1380-L1425), [`virtio.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/virtio/virtio.c#L2929-L3059), and [`virtio-pci.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/virtio/virtio-pci.c#L1540-L1597).

The same-run BIOS trace captured `virtio_gpu_features virgl 0` while QMP reported `prelaunch` and `running=false`, before the vCPU was released. The final trace contained that event exactly once. A separate paused/no-media TCG probe recorded the same startup event. This identifies the event's source as QEMU initialization; there was no additional feature callback from SeaBIOS, Limine, or the Seyrix diagnostic in the tested boot.

## Observed device activity

- The expanded BIOS trace recorded PCI BAR size probes and resource assignments. QMP changed the VGA and VirtIO-GPU BAR addresses from unassigned before firmware boot to assigned addresses after boot. The firmware wrote `0x103` to the VirtIO-GPU PCI Command register; bit 2 (Bus Master Enable) is clear. These firmware PCI operations are separate from the diagnostic's counters, which cover only guest-kernel write and BAR-probe attempts.
- QMP before and after boot reported an empty VirtIO guest-feature set and no status bits; `started` remained false. Both queue ring addresses stayed zero, and the trace contained no queue notification, VirtIO-GPU command, or scanout event. The available evidence shows no firmware activation or VirtIO-GPU DMA.
- The Standard VGA function remains a separate PCI device. Its BAR0 is the 16 MiB framebuffer region at `0xfd000000`; Limine reported `[0xfd000000, 0xfd3e8000)`, fully inside that region. The VirtIO-GPU BARs do not overlap it. QEMU's VGA model registers BAR0 as its own VRAM region ([`vga-pci.c`](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/hw/display/vga-pci.c#L219-L251)). After firmware resource assignment, the VGA mapping remains present through the diagnostic observation; no VirtIO-GPU scanout command or VGA BAR0 removal was recorded.
- The diagnostic profile's positive source allowlist excludes the VirtIO-GPU driver and DMA/storage activation paths. Its `pci_config_write_attempts=0` and `active_bar_probe_attempts=0` records apply to the diagnostic kernel only; they do not cover firmware BAR probes or assignments.

The initial QMP snapshot predates firmware BAR assignment, so it does not show an assigned framebuffer at that instant. Continuous visual output was not captured. The QMP resource snapshots, firmware mapping trace, Limine interval, and absence of VirtIO scanout changes support independent Standard VGA availability from resource assignment through the diagnostic handoff.

## Ownership gate recommendation

The current verifier rejects every `virtio_gpu_*` trace event, and its negative test classifies a lone `virgl 0` callback as feature negotiation. That rule mistakes QEMU's pre-vCPU reset callback for firmware activation. An absolute ban on all VirtIO-related firmware activity is broader than the framebuffer ownership property requires in this pinned QEMU profile. A narrower noninterference gate can allow the **exact, per-run pre-vCPU reset signature** and recorded firmware PCI resource assignment while preserving the ownership guarantees.

Before changing the gate, require these invariants:

1. Capture a trace and QMP VirtIO status/queue snapshot for the same VM before releasing the vCPU. Permit only the confirmed initialization signature there; reject every additional feature callback after release, including another `virgl 0`.
2. Keep firmware BAR probing/assignment evidence separate from guest counters. Require guest PCI writes and active BAR sizing to remain zero, Bus Master Enable to remain clear, guest features/status to remain empty, and queue descriptor/available/used addresses to remain zero.
3. Require no queue notifications, GPU commands, scanout changes, or DMA; preserve the unique VGA BAR0 match, stable mapping, and non-overlap with all VirtIO-GPU resources.
4. Add negative tests for an extra post-release feature callback, non-empty features/status, configured queue addresses, queue notifications, GPU commands or scanout, Bus Master Enable, DMA, VGA BAR movement/removal/overlap, and missing or mismatched trace/QMP evidence. Any incomplete instrumentation, changed device profile/QEMU binary, or ambiguous stage attribution fails closed.

Do not change the verifier in this investigation. The existing Phase 9G.5B bundle remains **REJECTED** under its current rule, and the new gate conditions have not been implemented or tested. UEFI provenance also remains blocked; OVMF was not booted and its VirtIO-GPU binding path is unresolved. These blockers keep Phase 9G.5C at **NO-GO**.

## Evidence and verification

- Existing rejected run: `build/verification/phase9g5b/run-25f3302dadc54acc917cd12edf1bbbe7/`.
- Same-run prelaunch boundary and full trace: `build/verification/phase9g5b1/prelaunch-boundary/`.
- Expanded QMP status, queue, PCI, and trace capture: `build/verification/phase9g5b1/expanded-boot-trace-confirmed/`.
- QEMU 11.0.50 (`v11.0.0-12631-g54e84cdc7a`), SHA-256 `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`; machine `pc-q35-9.2`, single-thread TCG, no passthrough, no physical devices or disks.
- Two controlled TCG traces completed. No automated verifier tests, UEFI boot, physical hardware test, or production GPU path was run.
