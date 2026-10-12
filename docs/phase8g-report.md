# Phase 8G engineering report

**COMPLETE — verified within the single-vCPU q35/TCG QEMU acceptance scope on
2026-10-12.** The complete Phase 8G runner finished with `status: PASS` and
`fullRegressionExecuted: true`. Native Ring 3 IPC, security, blocking, cleanup,
required memory profiles and configured relevant regressions passed before this
status was changed.

## Result and architecture

The resolved bootstrap moves exactly one parent-owned endpoint side to a child
at explicit `spawn_ipc`. Ordinary spawn inherits nothing. The child queries its
inherited handle without changing argv or the startup stack ABI. All fallible
loading/startup/thread creation precedes transfer, and transfer plus parent
publication occurs under IF exclusion before the child can execute. Failure
preserves the parent's capability. There is no global endpoint namespace,
public endpoint ID resolver, bearer-token lookup or PID-based authorization.
Knowing even the exact live handle value cannot authorize another process.

The transport has 16 connected pairs, eight handles per process, two eight-slot
FIFO queues per pair, 256-byte payloads and eight sender/receiver waiter slots
per side. Endpoint storage is exactly 74,496 bytes; ownership adds 136 bytes per
process. Send copies and validates a complete message before publication or
sleep. Receive validates the complete destination before consuming the head.
Both operations block by default, support IPC_NONBLOCK, recheck after wakeup,
and use the existing GS-aware atomic block and ordinary scheduler wakeups.
No graphics priority or scheduling policy was changed.

Closing a side revokes its handle, wakes waiters and discards messages destined
for that side. The peer drains existing incoming messages, then observes PIPE.
Termination revokes capabilities immediately, including when worker I/O delays
address-space teardown. Non-reused owner-scoped tokens prevent stale handle
reuse and fail closed on exhaustion. See the resolved [design](phase8g-design.md)
and [native API](native-ipc-api.md).

## Implementation

- `kernel/ipc/ipc.c`, `ipc.h`, `ipc_abi.h`: bounded transport, ownership,
  waiters, transfer, cleanup, counters and framing.
- Process lifecycle, native spawn and syscall dispatch: immediate revocation,
  atomic explicit inheritance, additive ABI version 1 syscalls 23/24 and 25
  dispatch entries; all earlier syscall numbers retained.
- `userland/libc/include/seyrix/ipc.h`: freestanding wrappers using the existing
  syscall6 bridge.
- `userland/apps/ipcserver` and `ipcclient`: separately compiled/validated static
  Ring 3 ELFs, never linked into the kernel. `New-Image.ps1 -Phase8G` packages
  them explicitly alongside a malformed-ELF negative fixture.
- Production-code host tests, native QEMU acceptance and an isolated regression
  assembly/C fixture for eight real blocked threads and forced cancellation.
  The fixture is absent from ordinary builds.

## Verification results

Focused host tests ran before QEMU. Five production-code groups pass:
ownership/foreign/stale handles and framing/copy faults; FIFO/full-duplex queues;
blocking predicates, spurious wake, source mutation, transfer/slot reuse during
wait and cancellation; endpoint/handle/waiter bounds and generation exhaustion;
and the real native spawn handler's load/thread/allocation/policy failure,
concurrent revocation, ordinary-spawn isolation and publication ordering.
The stronger transfer/reuse and spawn cases were also rerun successfully before
final evidence hashing.

Native app sessions and isolated lifecycle fixtures pass at every required RAM
profile:

| RAM MiB | Native PMM baseline/final | Native IPC resources after teardown | Lifecycle fixture |
|---:|---:|---|---|
| 64 | 14,845 / 14,845 | 0 endpoints, handles, messages, waiters | PASS |
| 128 | 31,196 / 31,196 | 0 endpoints, handles, messages, waiters | PASS |
| 256 | 63,898 / 63,898 | 0 endpoints, handles, messages, waiters | PASS |

Each native profile performs 60 full exchange cycles and 7,680 maximum-payload
round trips, explicit blocking send/receive, peer close/fault, parent fault and
orphan cleanup, foreign live-handle disclosure, stale/moved-handle rejection,
failed user copies, handle exhaustion, and 60 malformed-ELF spawn rollbacks.
Each records 146 processes created/terminated/reaped, 84 completed waits, four
expected contained faults, 15,480 sends and 15,456 receives. The 24-message
difference is intentional receiver-close discard. Shell status, open VFS handles,
process slots and invariant failures end at zero; four persistent kernel threads
remain, matching the established interactive baseline.

The isolated fixture verifies eight actual Ring 3 blocked senders and receivers,
competing wake/reblock behavior, successful drain, forced cancellation,
revocation under the deferred-I/O lifetime guard, PIPE after close, and exact
PMM/process/thread/IPC recovery. It uses the real syscall, scheduler and common
termination paths. The existing Phase 8D worker tests separately establish real
filesystem-worker stack/lifetime cancellation safety.

After IPC acceptance, these relevant regression suites passed:

- Phase 8F host and 64/128/256 MiB pixel/input/close/fault/forced-cancel/reuse
  matrix, plus 128 MiB ordinary fixture rejection and terminal restoration.
- Phase 8E's 44 production ELF host cases and 64/128/256 MiB native
  executable/argv/permission/fault/repeated-load recovery matrix.
- Phase 8D's 64/128/256 MiB memory/process/usercopy/real exhaustion/worker
  cancellation matrix, including the older process and native file tests.
- Production scheduler fairness/wakeup and clock/calibration/latency host tests.
- Physical writer build refusal, disarmed/protected-device/block-boundary gates,
  FAT32 contents/bounds/recovery, SXFS v3 core and VFS/ownership/poisoned-cut/full
  volume recovery, and power-sync refusal contracts.
- USB-only INTx, MSI, MSI-X and Both with hub/hotplug at 128 MiB, each with exact
  PMM recovery; USB topology/storage/mouse and console host regressions also ran.

The Phase 8F/8E/8D runners execute their targeted matrices with -SkipRegression;
the Phase 8G driver explicitly runs the related suites above rather than invoking
nested historical chains. This report claims those recorded suites.

## Evidence, preservation and storage protections

Primary evidence is `build/verification/phase8g`: `runner-summary.json`,
`host-results.json`, `ram-*-result.json` and serial logs, `lifecycle-*-result.json`
and logs, `deterministic-count-check.json`, `final-integrity-check.json`,
`source-sha256.json` and `artifact-sha256.json`. Final integrity checks verify
370 source files and ten archived binaries/images against their hashes. The
native IPC tested kernel is byte-for-byte identical to the restored ordinary
kernel. The ordinary ELF and all 13 initramfs records pass inspection; its map
contains no IPC lifecycle fixture, graphics cancellation fixture or isolated
storage writer symbols.

Regression evidence uses new `phase8f-8g`, `phase8f-8g-ordinary`, `phase8e-8g`,
`phase8d-8g` and USB `-8g` paths. Fixed-path historical host outputs were saved,
new outputs captured under `phase8g/regressions`, and all 90 original files
restored and hash-verified. `historical-host-check.json` records this check.
Phase 8F and Phase 7D historical documents remain unchanged, verified against
starting hashes in `historical-document-check.json`. Earlier root logs were
saved under `prior-root-logs`. The original IPC audit is retained with its
resolution appended. Extensive pre-existing uncommitted changes were preserved.

No physical device was opened, attached to these IPC VMs, formatted or written.
IPC introduced no changes to block/storage drivers, physical authorization,
protected-device ownership, manifests or writer fences. The existing physical
writer still refuses missing, legacy and mismatched authorization before
compilation/I/O. All storage host fixtures use mock storage; no physical-storage
acceptance claim is made.

Selected final SHA256 values (the full list is in artifact-sha256.json):

| Artifact | SHA256 |
|---|---|
| Ordinary/native IPC kernel | `81A4D7E013767F763F3091095552C4591EF6C0202231C0929E2AF00BE7F80A1A` |
| IPC acceptance ISO | `280CE52AA2D3C9555589DF70392936B89BBDEFB3C0015E7F179B85A2281C6F71` |
| ipcserver.elf | `3BD11339745B3FDFDBC8179C5638E2444DBF8E17AB789A8E3CD0E440A70BF735` |
| ipcclient.elf | `87A67AF209C5B634AC3731B63E2FACD49FF2BBBAADD8261102B68D5075E925C9` |
| Restored ordinary ISO | `F2EB3A2687DC561703499BBFCEEF09F2A62D87512B6142F7F4B1C6B13FEB4773` |

## Exact continuation checkpoint

Phase 8G has no outstanding implementation or acceptance work. The complete
command `./tests/Phase8G.ps1 -Qemu` exited successfully; exec session 72625 is
finished. `build/seyrix.iso` is the restored ordinary image, and the separately
packaged IPC acceptance image/apps remain under `build/verification/phase8g`.
Work remains in the existing uncommitted workspace. Phase 8H and Phase 9A are
unstarted. Acceptance scope is BIOS q35/TCG, one vCPU and 64/128/256 MiB; SMP and
physical-hardware IPC are outside the verified scope.

To reproduce independently without replacing this acceptance directory:
`./tests/Phase8G.ps1 -Qemu -EvidenceName phase8g-repeat`. A HostOnly or
SkipRegression run reports a partial status and cannot establish full acceptance.
