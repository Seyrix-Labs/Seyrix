# Seyrix — Phase 9G.1: Native Display Core

**Date:** 2026-10-22
**Status:** Implementation and required host/QEMU verification complete; `HardeningHost.ps1` is platform-limited on Windows.
**Base revision:** `1112c5dc9a9278a90799aba57b8968682a5209ad`
**Production ISO SHA-256:** `2a5ffe7218f54941ed7538cdf80c7c5681e7a2c512217f636d3597781df0fa53`

Phase 9G.1 adds a dormant, hardware-independent Display Core and a mock-only
verification profile. The existing `GFX_*` ABI, Aero compositor, and Limine
framebuffer presentation path remain unchanged. The preserved Phase 9G.0
architecture report is available at
[phase9g0-display-architecture.md](phase9g0-display-architecture.md).

## Implementation

The public ABI and core live in
[display_abi.h](../kernel/include/seyrix/display_abi.h),
[display.h](../kernel/include/seyrix/display.h), and
[display.c](../kernel/drivers/display.c). Syscall and process lifecycle hooks
connect the API to the kernel. `display_mock.c`, `display_test.c`, and the
`-DisplayTest` build profile contain test-only backend and access hooks. Host,
profile-audit, and mock-QEMU runners live under `tests/`.

### ABI and access control

Syscall 26 adds ABI version 1 operations for device, output, mode, capability,
session, buffer, presentation, and event access. Arguments use RDI for operation,
RSI for the opaque handle, and RDX for the versioned request. Existing syscall
numbers and syscall 22 graphics behavior remain unchanged. Exact layouts,
operation numbers, sizes, and errors are documented in the
[native display API](native-display-api.md) and
[syscall reference](syscalls.md).

Handles encode object type, slot, and generation. The core rejects stale handles
and retires generations instead of wrapping. `PROCESS_CAP_DISPLAY` is bit 32;
`PROCESS_CAP_ALL` remains 31. No normal process grant or child inheritance path
adds display access. Host coverage checks that a process with
`PROCESS_CAP_ALL` is denied, and the production profile audit verifies the
capability mask and spawn grant source.

The normal build includes the dormant Display Core only. Mock registration,
fault injection, generation controls, test-only inspection functions, and
privileged synthetic-process tests compile only in `-DisplayTest` or the host
test DLL. A normal-kernel ELF symbol audit verifies that mock and display-test
symbols and the test boot marker are absent.

### Object ownership, buffers, and limits

Static tables bound the core to 4 devices, 8 outputs, 16 modes per output, 4
sessions, 3 buffers per session, 8 pending submissions, and 32 queued events per
session. An output has one exclusive session lease. Sessions own their buffers,
event queues, and byte accounting. Buffers use kernel-owned PMM pages; user
memory is copied synchronously after complete range validation.

The limits are 1280×1024 dimensions, 5 MiB per buffer, 10 MiB per session,
16 MiB globally, and an 8 MiB PMM free-page reserve. The 5 MiB byte ceiling
takes precedence over maximum dimensions. The core checks `stride × height` for
overflow and rejects padded strides when the resulting byte size exceeds the
ceiling, before allocation.

Buffers follow `FREE → WRITING → READY → QUEUED → ACTIVE → RETIRED → FREE`.
Backend completion alone does not release the previous active buffer; the
backend must identify it as safe to reuse. Disconnects, event overflow, and
uncertain completion block new submissions and retain unsafe resources until
quiescence. Process reaping now quiesces display sessions before freeing the
process address space, so a failed quiesce does not leave a partially freed
process for a later reap attempt.

### Backend and legacy coexistence

The backend interface covers mode validation, buffer preparation, submission,
completion, output state, and session quiescence. Callbacks run without the
Display Core lock held. The mock models two outputs, synchronous and
test-controlled asynchronous completion, failure injection, disconnects, and
safe-release reporting. It advertises copy submission only; it never claims
VBlank or hardware page-flip support and never accesses or seizes the Limine
framebuffer.

No VirtIO-GPU driver, physical register access, display-mode change, or physical
controller handoff was implemented. Those remain outside Phase 9G.1.

## Verification

| Check | Result | Evidence |
| --- | --- | --- |
| Display Core host suite | PASS | [display-host-results.json](../build/verification/phase9g1/display-host-results.json) |
| Phase 8G host regression | PASS | Command output: `tests/Phase8GHost.ps1` |
| Normal and `-DisplayTest` kernel builds | PASS | `Build-Phase9A.ps1` and `Build.ps1 -DisplayTest` completed successfully |
| Normal-profile mock/capability audit | PASS | [display-profile-audit.json](../build/verification/phase9g1/display-profile-audit.json) |
| Isolated mock profile, BIOS 64 MiB | PASS | [serial log](../build/verification/phase9g1/display-test-bios-64MiB-20261022T140152Z-serial.log), [result](../build/verification/phase9g1/display-test-bios-64MiB-20261022T140152Z-result.json) |
| Isolated mock profile, UEFI 128 MiB | PASS | [serial log](../build/verification/phase9g1/display-test-uefi-128MiB-20261022T140153Z-serial.log), [result](../build/verification/phase9g1/display-test-uefi-128MiB-20261022T140153Z-result.json) |
| Phase 9E host and Aero QEMU matrix | PASS | [runner summary](../build/verification/phase9e/runner-summary.json): BIOS 64/128/256 MiB and UEFI 128 MiB |
| Phase 9F.4 drag and presentation QEMU regression | PASS | [result](../build/verification/phase9g1/phase9f4-drag-final/drag-tcg-result.json), [serial log](../build/verification/phase9g1/phase9f4-drag-final/drag-tcg-serial.log) |

The Phase 9F.4 run used TCG, one virtual CPU, 128 MiB RAM, and an ISO only; it
attached no physical disks. It verified window dragging, presentation metrics,
and graphics, IPC, render-memory, and compositor cleanup. QEMU results do not
verify physical-panel scanout or prove tear-free presentation.

`tests/HardeningHost.ps1` could not run on this Windows host. It exits before
the suite with: “Hardening native executable fixtures currently require a
POSIX host; existing DLL suites remain available on Windows.” The focused
Display Core host test, Phase 8G host suite, source grant audit, and normal ELF
profile audit passed. This limitation is not reported as a passing
`HardeningHost` result.

The Display Core host harness initially exposed unused test values, duplicate
memory-helper linkage, event-order assumptions, and overflow-event counting
assumptions. The harness was corrected, then passed in its final run. No
regression was suppressed or weakened.

## Limitations and phase boundary

Phase 9G.1 validates the core and ownership rules with host tests and QEMU mock
boots only. No physical GPU was initialized, no GPU registers were modified,
and no physical display handoff was attempted. The mock backend provides no
hardware timing or scanout guarantees. Phase 9G.2 was not started.
