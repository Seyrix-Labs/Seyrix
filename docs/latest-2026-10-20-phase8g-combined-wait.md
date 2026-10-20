# Seyrix Phase 8G combined graphics and IPC wait report

Date: 2026-10-20. This report records the combined event-wait work and the
Phase 8G verification completed in this checkout. The prior active report,
`docs/latest-2026-10-20-phase8b5.md`, is preserved in committed history at
`174ff88` (`build: verify rolling images reproducibly`).

## Result

Added `GFX_WAIT_ANY` as operation 17 on existing syscall 22. Userspace selects
graphics, IPC, or both with `GFX_WAIT_GRAPHICS`, `GFX_WAIT_IPC`, and
`GFX_WAIT_SOURCES`; the call returns the ready bitmask and consumes neither
queue. The inline wrapper is `gfx_wait_any(graphics_token, ipc_handle,
sources)`. Unselected handles must be zero. Invalid masks/argument combinations
return `-INVAL`; a revoked graphics lease or canceled process returns
`-ACCESS`; an invalid IPC handle returns `-BADF`; a disconnected IPC peer with
no queued messages returns `-PIPE`; a competing graphics waiter or full IPC
waiter table returns `-BUSY`.

## Synchronization and lifecycle

The syscall enters with interrupts disabled and keeps them disabled across both
readiness probes, registration in the existing graphics and IPC waiter slots,
and `thread_block_locked()`'s BLOCKED transition. On this single-CPU kernel,
IRQ producers cannot enqueue between the check and registration. IPC senders and
graphics producers enqueue before waking. After any wake, the syscall removes
its registrations and rechecks both sources, covering spurious wakes and both
sources becoming ready together. No allocation or polling loop is used in the
kernel wait path.

Graphics queue overflow/resync and device-disconnect events count as ready.
A graphics lease revoked while waiting wakes the thread and returns `-ACCESS`;
IPC close or handle movement wakes the thread and resolves through the existing
`-PIPE`/`-BADF` rules. Process termination cleans IPC registrations and revokes
graphics ownership when cancellation begins, including deferred I/O teardown.
Pending termination is checked before and after blocking. Queued messages remain
readable after peer closure; if graphics is also ready, its bit is returned
first, and `-PIPE` is reported once that graphics readiness is consumed.

The ordering relies on the repository's current uniprocessor, IRQ-exclusion
model. SMP would require a shared lock or equivalent atomic wait primitive and
is outside this change.

## Changes

- Added the combined-wait ABI and `gfx_wait_any()` wrapper; documented it in
  [native graphics API](native-graphics-api.md) and
  [native IPC API](native-ipc-api.md).
- Added IPC readiness/register/unregister helpers backed by the existing bounded
  receiver-wait table, and made waiter registration idempotent for the same
  thread.
- Added combined-wait readiness, wake, unregister, and cancellation handling
  to the graphics syscall. Graphics cleanup now revokes the lease at process
  cancellation request time.
- Added deterministic host coverage for prequeued graphics and IPC events,
  simultaneous readiness without consumption, blocked-source wakes, producer
  handoff, peer close, lease revocation, disconnect, process termination/fault,
  repeated waits, and bounded block counts.
- Added a Phase 8F QEMU scenario that waits for a mouse event and then an IPC
  acknowledgement while confirming the wait leaves each event queued.

## Verification

- `Phase8FHost.ps1 -EvidenceName phase8f-waitany`: PASS, including production
  graphics and IPC implementations and `graphics_wait_any_test`.
- `Phase8GHost.ps1 -EvidenceName phase8g-waitany`: PASS for existing IPC
  security, queue, blocking, limits, and spawn cases.
- Phase 8F QEMU graphics/input/pixel/recovery matrix: PASS at 64, 128, and
  256 MiB; ordinary 128 MiB fixture also passed. The combined graphics wake
  and IPC wake markers were observed in every memory profile. Process create,
  terminate, and reap counts matched (14); PMM recovery and existing graphics
  calls passed.
- Full `Phase8G.ps1 -Qemu -EvidenceName phase8g-waitanyfull`: PASS. The Phase
  8G wait/lifecycle QEMU matrix passed at 64, 128, and 256 MiB. Each profile
  ended with zero IPC endpoints, handles, messages, and waiters and exact PMM
  recovery. The runner also completed its configured host/QEMU regressions,
  including the Phase 8F QEMU matrix.
- BIOS QEMU integration passed. UEFI boot and BIOS/UEFI power checks ran in the
  separate Phase 7E leg of a full Phase 8F regression; the UEFI guest booted,
  but that run stopped at the unrelated storage-status assertion requiring at
  least four `skip-clean` devices. It reported three writable clean devices
  and one intentionally read-only USB device (`skip-read-only`). The combined
  graphics wait scenario itself was exercised under BIOS, not UEFI.
- No physical disks were accessed. QEMU tests used virtual devices and isolated
  fixtures. The Phase 8G full-run summary records `physicalStorageTouched=false`.

Evidence is retained under `build/verification/phase8f-8g`,
`build/verification/phase8g-waitany`, and
`build/verification/phase8g-waitanyfull` for this working checkout.

## Hardware and storage status carried forward

The preceding active report's Phase 8B.5 findings remain in commit `174ff88`:
QEMU inventory-only USB preflight passed, but the intended physical target has
no independently verified unique LU identity in this evidence. No physical
storage access, writes, or flushes are authorized or claimed here. Phase 8H
security scanning remains pending. See
[hardware compatibility](hardware-compatibility.md) and the retained
[Phase 8B.5 preflight procedure](phase8b5-physical-usb-preflight-procedure.md).

## Remaining limitations

- The combined-wait QEMU interaction was not repeated under UEFI firmware.
- The broader Phase 8F wrapper's unrelated Phase 7E storage-disposition
  assertion remains unresolved; it does not fail the Phase 8F graphics matrix
  or the full Phase 8G runner reported above.
- The wait synchronization currently depends on the single-CPU IRQ-disabled
  kernel model.
