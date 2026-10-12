# Phase 8G final acceptance

**Overall: COMPLETE within the single-vCPU q35/TCG QEMU scope.** Completed on
2026-10-12 after the full runner passed and restored/inspected the ordinary image.
`build/verification/phase8g/runner-summary.json` records `status: PASS`,
`fullRegressionExecuted: true`, all three memory profiles and no physical storage
activity. Engineering detail is in [report](phase8g-report.md).

| Criterion | Status | Reproducible evidence |
|---|---|---|
| Architecture and explicit capability bootstrap | PASS | [Design](phase8g-design.md); production spawn host tests: IF-clear move after fallible startup, ordinary-spawn isolation, unchanged argv/stack ABI, no endpoint resolver/PID grant. |
| Native Ring 3 message exchange | PASS | `phase8g/ram-{64,128,256}-result.json` and serial logs; independently compiled ipcserver/ipcclient ELFs and archived initramfs/ISO. |
| Endpoint permissions and process isolation | PASS | `host-results.json` and native security marker: disclosed foreign live handle, guessed/stale/moved handles, unauthorized spawn, failed-spawn ownership preservation. |
| Blocking send/receive, wakeups and peer termination | PASS | Three native profiles plus `lifecycle-{64,128,256}-serial.log`: eight actual blocked senders/receivers, recheck/reblock, peer close/fault/orphan and forced cancellation. |
| Invalid inputs and bounded resources | PASS | Production host and native proofs: full-span/write checks, failed receive atomicity, framing/flags, FIFO/fullness, endpoint/handle/waiter limits and generation exhaustion. |
| Process/endpoint/memory baseline recovery | PASS | Native PMM 14845/14845, 31196/31196, 63898/63898; zero final IPC resources/process/VFS slots. Lifecycle fixture additionally checks thread/process baselines and I/O-deferred revocation. |
| Relevant host/QEMU regressions | PASS | `phase8f-8g`, `phase8f-8g-ordinary`, `phase8e-8g`, `phase8d-8g`; scheduler/clock, USB topology/console, FAT32/SXFS/power and USB INTx/MSI/MSI-X/hub/hotplug results in the suite transcript and separate outputs. |
| Historical evidence and physical storage protection | PASS | `historical-document-check.json`, `historical-host-check.json` (90 restored files); physical build refusal and block gate host proofs; IPC/storage host tests use no physical disks. |
| Final artifacts and ordinary-image restoration | PASS | `final-integrity-check.json`, 370 source hashes and ten artifact hashes; inspected ordinary ELF/initramfs; fixture/writer symbols absent; native-tested kernel equals ordinary kernel byte for byte. |

All phase8g-relative evidence paths above are beneath `build/verification`.
The native profiles each record 146 process creations/terminations/reaps,
84 waits, four expected contained faults, 15,480 sends and 15,456 receives.
Twenty-four messages are intentionally discarded on receiver close. Counts are
measured after shell/orphan teardown.

Limits are 16 pairs, eight handles per process, eight messages per direction,
256 payload bytes and eight waiter slots per operation/side. Endpoint storage
is 74,496 static bytes. No kernel heap-backed queue growth is possible.

The complete reproduction command is `./tests/Phase8G.ps1 -Qemu`. Host-only or
SkipRegression results remain partial statuses. Phase 8H and Phase 9A remain
unstarted. Physical-hardware IPC, SMP and GUI protocols are outside this scope.
