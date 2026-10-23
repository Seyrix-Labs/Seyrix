# Phase 9G.5B.3 — VirtIO Status Callback Attribution

**Completed:** 2026-10-23  
**Result:** Callback attribution complete for the controlled BIOS TCG run. The existing BIOS ownership gate remains **NO-GO** and unchanged.

## Finding

The three post-vCPU-release status-zero callbacks rejected in Phase 9G.5B.2 have three distinct, directly instrumented QEMU sources:

1. A VM-state notification while QEMU transitions into running state. VirtIO-GPU is not started, so the callback repeats its current status.
2. A PCI Command-register write clearing Bus Master Enable (BME). QEMU disables the VirtIO backend and calls the status setter even though the current status is already zero.
3. The diagnostic runner's QMP stop after the guest completion marker. The VirtIO backend remains stopped, so QEMU repeats the current status again.

All three report status 0→0 at BDF 0000:00:03.0. The only actual VirtIO device reset in the run is a QOM reset callback before vCPU release, in prelaunch. No VirtIO PCI status-register write was observed. The Standard VGA BAR0 mapping and diagnostic framebuffer range remain stable.

This explains the rejection; it does not waive it. No verifier code or rejection rule was changed, and the modified QEMU was not used to satisfy the production ownership gate.

## Evidence and artifacts

The Phase 9G.5B.2 BIOS run was `eecbd902ab9843048769efa2e7ee9c52`. Its production-gated Windows QEMU hash was `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`; its raw trace hash was `20867255f6d74f468d2807dde52fab297640074a83864b02a75d5707e311ef90`. The 34/34 verifier tests passed at the tooling level, but the BIOS ownership run was rejected for three unattributed post-release status-zero callbacks.

The controlled attribution run was `dd79744fe19443de95f5be91cb87885a`, in `build/verification/phase9g5b3/run-dd79744fe19443de95f5be91cb87885a/`. It used the existing isolated ISO and the same `pc-q35-9.2`, single-threaded TCG, Standard VGA at 00:02.0, modern-only VirtIO-GPU at 00:03.0, BIOS, and dual-display topology. Passthrough and host GPU acceleration were disabled. The runner records `ownership_verifier_invoked: false`.

| Artifact | SHA-256 |
|---|---|
| Diagnostic ISO, 4,272,128 bytes | `0a25e78827ad37679b95ef5452d9a4362f0026ae346572cd01fce82b778716a8` |
| BIOS ROM | `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650` |
| Standard VGA option ROM | `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472` |
| Instrumented QEMU diagnostic binary | `2a2ddd6a9976811137e42e8c395061cce2fd6aa0d56839a6a180803eca376b36` |
| QEMU source patch | `49d8b5478cc1cdaa570c37d1f29909510fdf1a04493592507b25b6fef6e1167a` |
| Instrumented raw trace | `8f7f83be4cdc865a217750eb7dae0229c159d06c52c5da75594aac8a8e748105` |
| QMP initial snapshot | `2b56f48a26861d4bac64e413a8ff878f542552999cea81f94f1106c6ef7176c8` |
| QMP live snapshot | `8fbec96cf14a68fa772c6c2c656dd020c38a9dc26d27f8f44019140aeee4a1b3` |
| QMP final snapshot | `440ec379eb348b57cec14618056220a5b8a55665120635ab1d6563c4053d5b70` |
| Guest serial log | `71c406a4f018aecf551b786f7a2d3c062bfdb5b69be2c291b6c256b171fb4a01` |

The modified binary was built from pinned QEMU commit `54e84cdc7af22e1b6f3f309fea25404fac17beec`, version 11.0.50, as a separate Linux x86-64 diagnostic artifact. It used the x86-64 softmmu target and GCC 15.2.0. The build used `-Wno-error=unterminated-string-initialization` for an unrelated pre-existing compiler warning; this build-only override did not modify the source patch. The patch changes 11 QEMU files (274 insertions, 29 deletions) and adds nine trace events. The runner confirmed all 46 requested trace events were available. The build completed successfully; the BIOS guest reached `SEYRIX_OWNERSHIP_END` with result `OK`, and QEMU exited with code 0. The instrumented binary has its own hash and is not the production-gated QEMU identity.

Key run evidence is preserved in `launch.json`, `manifest.json`, `qemu-trace.log`, `qemu-trace-prelaunch.log`, `qmp-initial.json`, `qmp-live.json`, `qmp-final.json`, `qmp-progress.jsonl`, and `guest-serial.log` in the run directory above.

## Exact status-zero callback origins

The trace line references below are from the instrumented run. RunState numbers decode from the pinned source's `qapi/run-state.json`: 6 is prelaunch, 9 is running, and 4 is paused. The new events record source at the call site, not by matching timestamps to nearby events.

| Trace lines | Source and stage | Triggering operation | Status and PCI state | Classification |
|---|---|---|---|---|
| 2–9 | `virtio-pci-qdev-reset`, before vCPU release (`cpu=-1`, prelaunch) | QEMU PCI device QOM reset callback | Status 0→0; BDF 0000:00:03.0; Command 0x0000, BME clear | Genuine device reset. The reset trigger and reset routine are explicitly traced; it is not one of the three post-release callbacks. |
| 12–17 | `virtio-vmstate-change-stopped`, during QEMU transition to running (`cpu=-1`, runstate running) | VM-state callback with `running=1`, state 9, `backend_run=0` | Status 0→0; BDF 0000:00:03.0; Command 0x0000, BME clear | Internal lifecycle callback, not a device reset or guest status-register write. The word “stopped” describes the VirtIO backend (`backend_run=0`), not the VM; the recorded VM state is running. |
| 891–900 | `virtio-pci-command-master-clear-driver-ok`, while firmware executes (`cpu=0`, runstate running) | PCI Command write at config offset 0x4, size 2: 0x0000→0x0103 | Status 0→0; BDF 0000:00:03.0; Command 0x0103; BME clear | PCI Command side effect, not a device reset. QEMU calls the setter whenever BME is clear, even when there is no status change. |
| 142993–142998 | `virtio-vmstate-change-stopped`, after the guest completion marker (`cpu=-1`, paused) | Diagnostic runner's QMP `stop`; callback args record `running=0`, state 4, `backend_run=0` | Status 0→0; BDF 0000:00:03.0; Command 0x0103; BME clear | Internal lifecycle callback caused by the host-side diagnostic stop, not a device reset or firmware write. |

The three post-release callbacks are therefore the second, third, and fourth rows. The first row is a separate pre-vCPU QOM reset. The old 9G.5B.2 trace recorded four generic `virtio_set_status(..., 0)` events but could not identify their callers; this instrumented run shows the same four-event pattern with explicit sources.

At each status callback the captured state had zero guest feature bits, two queues, `started=0`, `vhost_started=0`, and `device_iotlb=0`. Both queues had zero descriptor, available, and used addresses; `inuse=0`; and zero available/used indices. The DMA address-space pointer existed, as it does for the device, but that pointer is not evidence of a DMA transaction. On the Command-write callback QEMU set `disabled=1`; on both VM-state callbacks the status remained unchanged. QMP initial, live, and final snapshots show no guest features, empty status, zero queue-ring addresses, and `started=false` / `vhost-started=false`.

## Why the Command write is not a reset

The source-specific trace distinguishes three paths:

- `virtio_pci_reset_trigger` appears once, at trace line 2, for `virtio-pci-qdev-reset`; `virtio_reset_attribution` follows at line 3. The QEMU reset path calls the VirtIO reset routine, which clears negotiated features, status, and queue state. This happens in prelaunch before vCPU release.
- `virtio_pci_status_register_write` appears zero times. The pinned build traces both legacy and modern VirtIO PCI status-register writes; neither produced an event in this run. There is no observed firmware write of zero to the VirtIO status register.
- `virtio_pci_command_write` appears once, at line 894, following the config transaction at line 891. `virtio_pci_write_config()` reads the new Command value, sees BME clear, sets the device disabled, stops ioeventfd, and calls the status setter with `old_status & ~DRIVER_OK`. Here `old_status` was already zero, so the callback is 0→0. It does not call the reset routine. No reset-trigger event follows it.

The two VM-state callbacks are explicit calls from `virtio_vmstate_change()`. That function calls the status setter with the existing status when `backend_run` is false. The first occurs while the VM is entering running state but VirtIO status has no DRIVER_OK bit; the second occurs when the diagnostic runner pauses QEMU after collecting the guest marker.

The QEMU instrumentation adds source labels and captures the previous/new status, CPU, runstate, operation arguments, PCI BDF and Command/BME, both feature words, start/disable/vhost state, IOTLB flag, and queue addresses, sizes, in-use count, and indices. The PCI status-register events include interface, register address, write value, access size, and previous/new status. The PCI Command event includes old/new Command and previous status. The PCI reset event includes BDF, reset operation, old status, Command, CPU, and runstate.

Source anchors in the pinned source copy are `hw/virtio/virtio.c:2285` for PCI context recovery, `virtio.c:2323` for the central attributed status setter, and `virtio.c:3633` for VM-state callbacks; `hw/virtio/virtio-pci.c:471` and `:1712` for legacy/modern status-register writes, `:828` for PCI Command handling, and `:2411` / `:2444` for the attributed reset and QOM reset callback.

## Firmware PCI work and framebuffer mapping

Trace lines 650–731 show firmware BAR sizing probes and readbacks. For the two display devices, the trace reports:

- Standard VGA 00:02.0 BAR0 readback `0xff000008`, indicating a 16 MiB prefetchable memory BAR; BAR2 readback `0xfffff000`, 4 KiB.
- VirtIO-GPU 00:03.0 BAR1 readback `0xfffff000`, 4 KiB; BAR4 readback `0xffffc00c`, a 16 KiB 64-bit prefetchable BAR.

Firmware then assigns VGA BAR0 to `0xfd000000` (line 871), VGA BAR2 to `0xfebf0000` (line 865), VirtIO BAR1 to `0xfebf1000` (line 867), and VirtIO BAR4 to `0xfe000000` (lines 873–875). QEMU records the mappings at lines 884–893. The VirtIO Command write follows at line 891 and its attributed callback at line 895. This order ties the callback to the resource-programming Command write.

The QMP live and final snapshots agree: VGA BAR0 is `0xfd000000` with size `0x01000000`; VirtIO BAR1 is `0xfebf1000` with size `0x1000`; and VirtIO BAR4 is `0xfe000000` with size `0x4000`. The guest diagnostic reports framebuffer physical base `0xfd000000`, size `0x3e8000`, 1280×800, pitch `0x1400`, and 32 bpp. The framebuffer range `[0xfd000000, 0xfd3e8000)` lies within Standard VGA BAR0 `[0xfd000000, 0xfe000000)` and ends well before the VirtIO BARs. The only later VGA mapping add/delete in the trace is the separate BAR6 option-ROM probe; BAR0 is not removed or moved. Live and final QMP maps are unchanged.

The diagnostic kernel reported `pci_config_write_attempts=0` and `active_bar_probe_attempts=0`. Those are kernel-only counters; they do not describe BIOS activity. The QEMU trace contains firmware PCI config traffic, including the BAR probes, assignments, and the Command write. The BIOS attribution is inferred from that ordered PCI resource-programming sequence and the later read-only kernel enumeration; QEMU does not identify the exact BIOS function that issued the write. The guest's zero counters do not erase or contradict the firmware transactions.

## VirtIO-GPU, queue, DMA, and scanout impact

The Command value 0x0103 has I/O and memory decoding enabled, but PCI_COMMAND_MASTER (bit 0x4) is clear. The status callback did not change status, guest features, or queue state. The VirtIO queue descriptor/available/used addresses remained zero and `inuse` remained zero in all status traces and QMP snapshots. There were no VirtIO PCI status-register writes, queue notifications, VirtIO PCI notifications, or VirtIO-GPU command events. The sole `virtio_gpu_features virgl 0` event is QEMU device setup, not a guest GPU command. There were also no traced MMIO writes into either VirtIO-GPU BAR range.

On this evidence, none of the three post-release callbacks initialized queues, initiated VirtIO-GPU scanout, or enabled PCI bus mastering. The Command callback disables the VirtIO backend because BME is clear. Standard VGA framebuffer placement and mapping remain stable and independent of the VirtIO-GPU BARs.

The pinned QEMU trace set has no generic PCI DMA transaction event. Therefore this run cannot prove absence of every possible DMA transaction at the system level. For VirtIO-GPU, the observed BME-clear state, empty feature negotiation, zero queue addresses/in-use, and absence of notifications or GPU commands show no enabled VirtIO queue-DMA or scanout path. Treat that as a well-supported inference, not a direct generic DMA trace result.

## Remaining coverage limits

- Firmware caller identity is not emitted by QEMU's generic PCI config trace. BIOS attribution for the Command write is based on the BAR assignment ordering and the read-only diagnostic counters; the exact firmware routine is not identified.
- This QEMU version does not support nonzero PCI domains. The attribution helper records segment 0000 and reads bus/slot/function and Command from the parent PCI device. This is exact for the tested q35 topology. Non-PCI transports do not have a PCI BDF and use their transport-specific source instrumentation; a generic callback with no PCI parent retains unknown PCI context.
- All in-tree direct status-set call sites in the pinned source are routed through explicit source labels. The exported legacy `virtio_set_status()` fallback remains and labels any caller that uses it as unattributed; no such fallback event occurred in this run. Out-of-tree callers are not covered by this source audit.
- Generic DMA transactions are not traced, as described above.

## Gate recommendation and UEFI status

**BIOS: NO-GO under the existing ownership gate.** Attribution is complete and indicates that the three rejected callbacks were two no-op VM-state notifications and one no-op PCI Command side effect, not post-release device resets or status-register writes. However, the existing verifier still rejects the BIOS run, and its rule and rejection semantics remain unchanged. This report does not authorize a waiver or begin Phase 9G.5C. The instrumented binary was used only for this controlled diagnostic and cannot satisfy the production gate without independent validation. No gate-rule change is proposed here; a separate change would need its own review and negative tests before implementation.

**UEFI: BLOCKED / not tested.** No UEFI boot was attempted. The 9G.5B.2 assessment records that the installed OVMF image is opaque, the selected OVMF profile includes VirtioGpuDxe, and no safe per-device exclusion or GOP-to-PCI handoff provenance was established. BIOS attribution does not resolve those UEFI limits; keep UEFI ownership separate and NO-GO.

## Verification performed

- Built the modified pinned QEMU diagnostic binary successfully and confirmed its version and separate SHA-256 identity.
- Ran the controlled BIOS/TCG diagnostic using the existing isolated ISO and dual-display topology. QEMU exited 0 and the guest reported `result=OK`.
- Confirmed the trace event names were available and captured the prelaunch, live, final, QMP progress, serial, PCI config, mapping, VirtIO state, and callback-source evidence.
- Did not rerun the 34-test Phase 9G.5B.2 verifier suite, invoke the production ownership gate, change verifier or test files, boot UEFI, access physical GPUs or disks, enable passthrough, modify Aero, activate the production GPU driver, start Phase 9G.5C, or push to GitHub.

## Repository preservation note

The existing `docs/latest-2026-10-23-phase9g5b2.md` was untracked before this work. It was preserved unchanged rather than removed before its contents exist in committed Git history, as required by AGENTS.md. The new Phase 9G.5B.3 report is at this path; the older untracked report remains present.
