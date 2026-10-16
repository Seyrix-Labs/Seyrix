# Phase 8B.4 — Live USB Fault Injection and Recovery Safety

**Date:** 2026-10-16
**Branch:** `phase8b4-usb-fault-hardening`
**Baseline:** Phase 8B.3 commit `28a75b0` (`feat(usb): add independent reboot verification baseline`)

## 1. Result summary

The Phase 8B.4 harness completed **8/8 live QEMU scenarios**. Each scenario used a new 16 MiB disposable regular-file-backed image and a separate read-only decoy. Every configured fault fired and was evidenced by QMP or a guest record captured by the host. For xHCI, that record comes from the guest UART and is not an independent host/controller event signal. All eight Boot A/Boot B pairs passed full-image comparison, changed bytes stayed inside the declared 4,096-byte scratch interval, and each decoy remained byte-for-byte unchanged. The fresh Boot B verifier classified seven images as `EXPECTED_PATTERN` and one as `ORIGINAL_SNAPSHOT`.

The run adds genuine USB device removal, QEMU block-backend errors observed through the USB mass-storage path, and test-only xHCI completion suppression/delay after a real QEMU completion event. It does **not** implement a QEMU USB mass-storage model that emits short packets, malformed CSWs, endpoint stalls, or silent command timeouts. Those scenarios remain host-model-only or not live-verified; this report does not claim broader USB transport coverage than the evidence supports.

## 2. Baseline and safety boundary

The repository started on the Phase 8B.3 branch at `428cd8e` with Phase 8B.3 changes uncommitted and the untracked `artifacts/phase8a-usb-storage-readonly/` directory present. The Phase 8B.3 implementation and its 18-case report were verified. Those Phase 8B.3 changes were recorded separately as baseline commit `28a75b0`, then branch `phase8b4-usb-fault-hardening` was created from that commit. The existing Phase 8A artifact remains untracked and preserved.

All destructive operations described here used only newly created regular files attached to QEMU. No raw host disk, physical storage device, USB passthrough, boot partition, or physical write path was used. No additional Phase 8B.4 commit, push, merge, physical test, or Phase 8B.5 work was performed; `28a75b0` is the separate Phase 8B.3 baseline commit.

## 3. Injection architecture and exact boundaries

The injection mechanisms are gated by `SEYRIX_USB_STORAGE_FAULT_INJECTION`. `scripts/Build.ps1` defines that macro only for the opt-in experimental writer plus a fault-injection fixture confined to the dedicated test root. The fault build cannot be combined with the reboot verifier or ordinary production profile. Fault IDs are unique per fixture (`<fault-type>-<12 hex chars>`); the full ID and run ID are included in the structured results. Each fixture permits one bounded trigger at one named fault point.

Three boundaries are exercised:

1. **QEMU USB device removal:** the guest emits `USB_FAULT_GATE_WAIT` after WRITE data OUT and before CSW, or immediately before the readback CBW. The host records the QMP `DEVICE_DELETED` event for `targetdev`, then releases the gate. This tests actual disappearance of the emulated USB mass-storage device at a deterministic point in the guest BOT exchange.
2. **QEMU block backend (`blkdebug`):** `write_aio`, `flush_to_disk`, and `read_aio` errors are targeted at the backing file operation. The USB mass-storage model returns the resulting error through the guest's real USB/BOT/SCSI path. QMP `query-blockstats` independently records the failed operation count. This is a backend-originated device error, not a fabricated guest return value or a malformed USB packet.
3. **Guest xHCI event-consumer test hook:** after the guest has consumed a real successful QEMU xHCI Transfer Event for the target request, a test-only hook either suppresses delivery to the waiting request or defers and replays it. The log includes the fault ID, event code, and that controller completion was observed. Suppression drives the guest's real xHCI timeout and quarantine path. This is **not** evidence that QEMU hardware lost an event; it is a deterministic driver-side completion fault applied after a real QEMU event.

There is no custom QEMU USB device model in this phase. The test-only hook and serial gate are absent from ordinary production and read-only builds.

## 4. Modified and new files

Modified:

- `kernel/arch/x86_64/serial.c`
- `kernel/drivers/tty.c`
- `kernel/drivers/usb/usb_storage.c`
- `kernel/drivers/usb/xhci.c`
- `kernel/drivers/usb/xhci_device.c`
- `kernel/drivers/usb/xhci_internal.h`
- `kernel/include/seyrix/arch.h`
- `kernel/include/seyrix/usb_storage.h`
- `scripts/Build.ps1`
- `tests/UsbNegative.ps1`
- `tests/UsbStorageRebootVerificationQemu.ps1`
- `tests/UsbStorageWriteQemu.ps1`

New:

- `tests/UsbStorageFaultInjectionQemu.ps1`
- `tests/usbwrite/fault_fixture.py`
- `docs/phase8b4-usb-fault-hardening-report.md`

The new harness writes per-case logs, manifests, original images, block statistics, and the aggregate machine-readable results beneath `build/verification/usb-storage-fault-qemu/` (ignored build output).

## 5. Live QEMU fault matrix

All cases used LBA 128 and exactly 4,096 scratch bytes. The 512-byte cases used 8 sectors; the 4096-byte cases used 1 sector. WRITE(10) and WRITE(16) were both exercised. `wr/fail-wr`, `flush/fail-flush`, and `fail-rd` below are target-backend QMP `query-blockstats` operation counters. The Boot B backend was read-only in every case and recorded zero writes and zero flushes.

| Fault ID (run-specific suffix in JSON) | Exact point and injection boundary | QMP target evidence | Guest transport / transaction | Boot B classification | DMA containment |
|---|---|---|---|---|---|
| `disconnect-after-write-data-*` | `after_write_data_before_csw`, QMP `device_del` | 1 write attempt, 0 flushes | `device_gone` at `write_csw`; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `EXPECTED_PATTERN` | Not required; no uncertain xHCI completion |
| `disconnect-before-readback-*` | `before_readback_cbw`, QMP `device_del` | 1 write, 1 flush | `device_gone` at `readback_cbw`; `WRITE_OUTCOME_UNKNOWN`, lease frozen pending verification | `EXPECTED_PATTERN` | Not required; no uncertain xHCI completion |
| `backend-write-error-*` | `write_csw`, QEMU `blkdebug write_aio` | 1 failed write, 0 flushes | Valid failed CSW; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `ORIGINAL_SNAPSHOT` | Not required; command returned a device error |
| `backend-flush-error-*` | `flush_csw`, QEMU `blkdebug flush_to_disk` | 1 write, 1 failed flush | Valid failed CSW; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `EXPECTED_PATTERN` | Not required; command returned a device error |
| `backend-readback-error-*` | `readback_data_in`, QEMU `blkdebug read_aio` | 1 write, 1 flush, 1 failed read | `bot_protocol_error` at `readback_csw`; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `EXPECTED_PATTERN` | Not required; no uncertain xHCI completion |
| `lose-xhci-write-data-completion-*` | `write_data_out`, guest xHCI event consumer after a real QEMU event | 1 write, 0 flushes | `xhci_completion_uncertain`; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `EXPECTED_PATTERN` | Quarantined; all checks below passed |
| `delay-xhci-write-data-completion-*` | `write_data_out`, same event consumer; bounded delay then replay | 1 write, 1 flush | `ok`; `PATTERN_VERIFIED`, lease released | `EXPECTED_PATTERN` | Not required; completion was replayed |
| `lose-xhci-flush-csw-completion-*` | `flush_csw`, guest xHCI event consumer after a real QEMU event | 1 write, 1 flush | `xhci_completion_uncertain`; `WRITE_OUTCOME_UNKNOWN`, lease frozen | `EXPECTED_PATTERN` | Quarantined; all checks below passed |

The exact run-specific fault IDs, USB operation, interval, host evidence, guest outcome, complete QMP statistics, QEMU process IDs, verifier result, and integrity fields are in `build/verification/usb-storage-fault-qemu/results.json`. All eight rows report `fault_fired=true` and `status=PASS`.

## 6. Transaction safety and observed media state

The writer result and media observation are separate. A transport error is not treated as proof that the target was unchanged: the backend WRITE error case returned a valid failed CSW and Boot B observed `ORIGINAL_SNAPSHOT`; the flush and readback errors returned an unknown transaction while Boot B observed the complete `EXPECTED_PATTERN`. The lost WRITE completion case also observed the full expected pattern even though the transaction remained uncertain.

For an ambiguous WRITE, the guest transitions to `WRITE_OUTCOME_UNKNOWN`, freezes the lease, does not retry, does not restore the original snapshot, and does not start a follow-on flush. QMP confirms zero flush attempts for the after-WRITE disconnect, backend WRITE error, and lost WRITE-data-completion cases. When failure occurs after a successful write (for example, during flush or readback), the previously issued flush count remains visible; the transaction is still frozen and no subsequent write or automatic restore occurs. A readback failure never converts a failed verification into permission to repeat the write.

The harness sums successful and failed QMP write-operation counters and requires exactly one target write attempt per case; a retry or extra write fails the case. It likewise requires the exact expected flush-attempt count and rejects successful or failed write/flush attempts on the decoy and Boot B backends.

The disconnect-before-readback case had already returned from WRITE and SYNCHRONIZE CACHE, but the transaction remains unverified and frozen. Its transaction status is intentionally kept separate from Boot B's positive byte observation.

## 7. Reboot verification and image integrity

Each scenario used a newly created 16 MiB raw regular-file image, a saved complete original reference, a deterministic expected pattern, and a separate decoy image. The harness recorded the exact scratch interval, checked that the initial image matched its saved SHA-256 reference, and ran Boot A with the isolated experimental writer. It terminated Boot A before starting a fresh verifier QEMU process with a separate read-only ISO and read-only backends. The verifier rediscovered the target identity and geometry, then read precisely the authorized interval.

After both boots, the host compared the complete resulting image against the appropriate expected complete image (original or original-with-pattern-in-scratch), and checked that no byte outside the authorized scratch interval changed. **8/8** Boot A comparisons, **8/8** Boot B comparisons, and **8/8** scratch-confinement and decoy-hash checks passed. All Boot A and Boot B process IDs are distinct. The verifier made zero write and zero flush operations according to QMP.

## 8. xHCI timeout and DMA quarantine

The xHCI lost-completion cases reached the real request timeout path. In these request-timeout runs, guest readbacks reported:

- `interrupts_masked=true`
- `halt_requested=true` and `halt_confirmed=true`
- `pci_bus_master_disabled=true`
- `dma_page_count=52`

Both runs logged an actual retained xHCI DMA page count of **52**; the harness parses this count and requires it to be greater than zero. The `dma_resources_retained`, `controller_submissions_blocked`, and `device_slots_invalidated` fields in `USB_XHCI_QUARANTINE_RESULT` are implementation assertions, not independent observations. The source path sets `c->failed`, which the request entry points check before submissions, and marks occupied software device records inactive/quarantined. No follow-up request was issued to independently test the submission guard, and no hardware `Disable Slot` command is sent; therefore the JSON field `device_slots_invalidated` does not prove hardware slot teardown.

The timeout path masks xHCI interrupt enable, asks the PCI IRQ API to disable the owned MSI/MSI-X vector and disables legacy INTx, then reads back interrupt state. It requests controller halt and records the `HCHalted` readback, disables PCI bus mastering and reads it back, and leaves the DMA pages resident. Endpoint reset is not treated as proof that outstanding DMA has stopped. The tested request-timeout path ran outside interrupt context and confirmed these readbacks.

Fatal HSE/HCE currently calls the quarantine helper from the xHCI interrupt handler. The PCI IRQ API refuses MSI/MSI-X disablement while already in interrupt context; on that path IMAN/USBCMD masking, INTx disablement, and bus-master disablement are attempted, but MSI/MSI-X disablement is not confirmed by this test. Fatal-event containment remains a separate unverified path.

`tests/UsbNegative.ps1` also exercised six xHCI controller fault cases, including completion timeout. Its timeout expectation was updated to require retained DMA pages and the structured containment fields instead of expecting uncertain DMA memory to be freed. A controller-halt failure or bus-master-disable failure was not separately injected; only successful containment under the exercised timeout is verified.

## 9. Complete scenario status

### `LIVE_QEMU_VERIFIED`

- Device disappearance after WRITE data OUT and before CSW; the host observed QMP `DEVICE_DELETED`, and the guest reached `device_gone` while awaiting CSW.
- Device disappearance immediately before the readback CBW.
- Backend-originated WRITE, SYNCHRONIZE CACHE/flush, and readback errors, each independently evidenced by QMP failed-operation statistics and guest response through the real USB mass-storage path.
- Lost and delayed xHCI request completion, using the explicitly limited post-event guest hook described above. These exercise the guest timeout/replay path; they do not reproduce a physical or QEMU-controller event loss.

### `HOST_MODEL_ONLY`

The `UsbWriteHost.ps1` BOT/SCSI and transaction host tests cover short bulk stages, malformed/signature/tag/residue CSW cases, failed and phase-error CSWs, endpoint stall/recovery, modeled WRITE/cache timeout and disconnect, readback mismatch, and lease/uncertain-outcome rules. These validate host-side logic only; they do not count as live USB faults.

### `NOT_LIVE_VERIFIED`

- An interrupted data transfer distinct from the host-model short bulk-stage cases.
- A silent missing-CSW timeout without device removal. Hot-unplug before CSW is live, but it does not model a silent CSW drop.
- A true QEMU xHCI/controller lost event or controller hardware error.

No missing evidence is replaced by a host-model result. The report's per-scenario classifications above remain distinct.

### `NOT_RUN`

- Physical-device testing of any kind, including the future read-only hardware preflight; no physical hardware was attached or inspected.
- Targeted failures of controller halt, MSI/MSI-X masking, PCI bus-master disablement, DMA quarantine, or hardware slot teardown; these failure injections were not attempted.
- Real device firmware, real USB electrical disconnect timing, real DMA/IOMMU behavior, and physical storage persistence behavior.

## 10. Regression results

| Test | Result |
|---|---|
| Phase 8B.2 `UsbStorageWriteQemu.ps1` | **PASS — 11/11** |
| Phase 8B.3 `UsbStorageRebootVerificationQemu.ps1` | **PASS — 18/18** |
| Phase 8B.4 `UsbStorageFaultInjectionQemu.ps1` | **PASS — 8/8**, all fired; whole-image and decoy checks 8/8 |
| `UsbWriteHost.ps1` BOT/SCSI, transaction, and command allowlist checks | **PASS** — script does not emit a case total |
| `UsbTopology.ps1` production/diagnostic/verifier topology and CDB allowlists | **PASS** — script does not emit a case total |
| `UsbStorageReadOnlyDiagnosticQemu.ps1` | **PASS** — one QEMU diagnostic run; no case matrix |
| `UsbNegative.ps1` xHCI controller fault matrix | **PASS — 6 cases**, including retained-DMA timeout containment |
| `UsbKeyboard.ps1` targeted USB-only keyboard regression | **PASS** — one targeted scenario |
| `Phase7C2.ps1` broad read-only USB/storage regression | **PASS** — 14 USB2/SuperSpeed BIOS/UEFI storage configurations, 18 keyboard cases, and raw UEFI USB image checks |
| `StorageHost.ps1` | **PASS** — script does not emit a case total |
| `Fat32Host.ps1` | **PASS** — script does not emit a case total |
| `Fat32Qemu.ps1` | **PASS** — QEMU regression matrix; script does not emit a case total |
| `VfsRegression.ps1` | **PASS** — 64, 128, and 256 MiB configurations |
| `Smoke.ps1 -Production` | **PASS** — one production smoke boot |
| `scripts/Validate-Tools.ps1 -Stage Kernel` | **PASS** — kernel tools validation |

Production and read-only builds still reject WRITE and FLUSH commands through their existing source profiles and host allowlist tests. The ordinary production kernel and ISO were scanned for `USB_FAULT_GATE_WAIT`, `USB_FAULT_FIRED`, `USB_XHCI_FAULT_FIRED`, and `USB_RUNBOUND_INPUT_ARMED`; none were present. Fault injection remains an explicit isolated experimental-writer build option.

## 11. Future read-only preflight readiness

The evidence supports continuing software preparation for a **future read-only** hardware preflight: the existing diagnostic/verifier command allowlists still reject writes and flushes, and the production image contains no test fault markers. QEMU establishes only virtual-device behavior. Before any physical preflight, hardware identity, geometry, topology, and read-only command behavior still require separate verification. This phase does not authorize physical writes or establish readiness for a write experiment.

## 12. Remaining hardware-specific risks

QEMU's mass-storage emulation and regular-file backend do not model device firmware, controller errata, bus signal integrity, actual power loss, media cache durability, real-device partial writes, IOMMU isolation, or hardware DMA races. The backend error cases verify how the guest handles errors delivered through the emulated USB path, but not how a physical device chooses to report or persist those errors. Malformed BOT packet and endpoint-stall coverage still requires a device-boundary QEMU model or another independently observable transport injector before it can be called live-verified.
