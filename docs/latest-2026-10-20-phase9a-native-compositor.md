# Seyrix Phase 9A — First Native Userspace Compositor

Date: 2026-10-20
Result: **PASS**

The previous active report, Phase 8G combined graphics and IPC wait, is
preserved in commit `15a0f55` (`kernel: add combined graphics and IPC event
wait`).

## Architecture

Added Aero's first compositor as the Ring 3 `aerocomp` process. It owns the
existing graphics lease and a single 128×64 XRGB8888 surface used as a 32 KiB
composition tile. It keeps two bounded client pixel buffers, composes the
background, overlapping windows, borders, title text, cursor, and client
pixels in software, then presents only tiles intersecting the changed area
where practical. The graphics subsystem, surface limits, and four-slot limit
remain in place; no kernel window manager, GPU path, shared surface, or raw
memory/device interface was added.

The two static clients are independent ELF64 processes. Aero creates one
capability-moved IPC endpoint per client. The compositor assigns the window ID,
stack order, focus, and placement. Tab cycles focus; a left click raises a
window. Keyboard presses are sent only to the focused client, and mouse events
are sent only when they fall inside that client's content. Escape requests an
orderly close. Aero Two's F12 handler deliberately raises an invalid-opcode
fault to prove client recovery.

The ordinary boot path remains the native shell. `New-Image.ps1 -Phase9A`
selects Phase 8F/G plus Aero initramfs contents, while
`scripts/Build-Phase9A.ps1` rebuilds the canonical `build/seyrix.iso` with the
three Aero programs and retained graphics/IPC examples. No Chroma implementation
or Chroma design reference is present; Aero is the desktop target.

## Wait and process changes

The existing operation 17, `GFX_WAIT_ANY`, accepted one IPC handle plus
optional graphics input. Two independent clients require one atomic wait across
two handles. Added a bounded two-handle wait-set form to that same syscall and
the `gfx_wait_any_set()` wrapper. It validates the copied set, registers both
IPC receive waiters and the graphics waiter atomically, and returns a bit per
ready source without consuming queued events/messages. A disconnected, drained
peer is returned ready in set mode so Aero can retire that channel. The legacy
single-handle form keeps its prior behavior.

Added `SEYRIX_WAIT_NOHANG` and `wait_nonblock()` on the existing child wait
syscall so Aero can reap completed clients between events. IPC-spawned clients
receive only their moved endpoint and no graphics capability; ordinary spawn
continues to inherit its existing graphics grant. Both Aero clients verify that
`gfx_acquire()` is denied. IPC remains copied, bounded, and private to owned
handles; no address-space mapping was added.

## Version 1 Aero IPC protocol

Transport uses the existing `ipc_message` ABI: 256-byte payload limit and 272
bytes per record. Aero messages use explicit version-1 structures for
`REGISTER`, `REGISTERED`, `CREATE`, `CREATED`, `PIXELS`, `READY`, `FOCUS`,
`KEY`, `MOUSE`, `CLOSE_REQUEST`, and `CLOSED`. The compositor checks transport
version/reserved fields, exact control-message sizes, app and window IDs,
client dimensions, pixel offsets/counts, and exact pixel-message lengths before
applying updates. A pixel update carries at most 60 XRGB8888 pixels. Supported
client bounds are 72×36; the two examples use 48×24. The protocol and complete
architecture are documented in [Aero compositor](aero-compositor.md), with
the wait and capability behavior in [native graphics](native-graphics-api.md),
[native IPC](native-ipc-api.md), and [processes](processes.md).

## Files

Created:

- `docs/aero-compositor.md` and this active engineering report.
- `scripts/Build-Phase9A.ps1`.
- `tests/Phase9A.ps1`, `tests/Phase9AHost.ps1`, `tests/aero_host.c`,
  `tests/phase9a_host.py`, and `tests/phase9a_qemu.py`.
- `userland/aero/core.c`, `core.h`, and `protocol.h`.
- `userland/apps/aerocomp/main.c` and `userland/apps/aero/main.c`, `one.c`,
  and `two.c`.

Modified:

- Kernel graphics/process ABI and implementation:
  `kernel/drivers/graphics.c`, `kernel/include/seyrix/abi.h`,
  `kernel/include/seyrix/graphics_abi.h`, `kernel/include/seyrix/process.h`,
  `kernel/process/process.c`, and `kernel/syscall/process_syscalls.c`.
- Build packaging: `scripts/New-Image.ps1` and
  `scripts/New-Initramfs.ps1`.
- Host coverage: `tests/graphics_host.c`, `tests/phase8f_host.py`,
  `tests/ipc_host.c`, and `tests/hardening_capabilities_host.c`.
- Userspace wrappers: `userland/libc/include/seyrix/graphics.h`,
  `userland/libc/include/seyrix/libc.h`, and `userland/libc/syscalls.c`.
- Permanent documentation: `docs/architecture.md`,
  `docs/native-application-development.md`, `docs/native-graphics-api.md`,
  `docs/native-ipc-api.md`, and `docs/processes.md`.

## Verification

Final command: `pwsh -NoProfile -File tests/Phase9A.ps1 -EvidenceName phase9a-final`.
It rebuilt the native kernel, graphics and IPC examples, Aero compositor and
both clients; produced and validated the canonical BIOS/UEFI El Torito ISO; ran
the Aero core, Phase 8F graphics/input/wait, and Phase 8G IPC production host
suites; then ran the actual programs in QEMU.

| QEMU boot | Result | PMM baseline = final |
| --- | --- | ---: |
| BIOS, 64 MiB | PASS | 14,804 frames |
| BIOS, 128 MiB | PASS | 31,155 frames |
| BIOS, 256 MiB | PASS | 63,857 frames |
| UEFI, 128 MiB | PASS | 19,146 frames |

Each QEMU profile used one vCPU, q35/TCG, virtual xHCI keyboard/mouse, and no
attached physical disks. The guest framebuffer was 1280×800. QMP screenshots
and independent pixel checks confirmed the overlapping blue Aero One and amber
Aero Two windows, mouse focus selection, Tab focus change, focused-client key
delivery, and unchanged unfocused-client content. Aero Two then faulted with
status 134; Aero One remained visible and accepted input. Both applications
closed normally in a second compositor session.

For every profile, process creation/termination/reaping matched at 7/7/7,
process slots and open handles ended at zero, six child waits completed, one
user fault was contained, and invariant failures were zero. PMM counts matched
exactly. Aero logged `AERO_GRAPHICS_CLEANUP PASS`, `AERO_IPC_CLEANUP PASS`, and
`AERO_COMPOSITOR_EXIT PASS` for both compositor sessions. Final IPC statistics
were zero endpoints, handles, queued messages, and waiters. The post-cleanup
compositor also reacquired graphics, allocated all four surface slots, and
confirmed the fifth allocation returned `-NOSPC`.

The Phase 8F production graphics host suite exercised the new two-handle wait
set, malformed set layouts, readiness per endpoint, simultaneous graphics and
IPC readiness, peer disconnect, wake and waiter cleanup. The Phase 9A host suite
exercised the production Aero composition/update core with dimension and framing
rejections, pixel clipping, stacking/focus, removal, and title rendering. The
Phase 8G host suite passed ownership, framing, FIFO, blocked-operation, cleanup,
capacity, and token-exhaustion checks. The actual compositor event loop uses
the atomic blocking wait and has no polling loop; host wait tests observed one
block per injected wake.

Evidence is retained under `build/verification/phase9a-final/`, including the
per-profile JSON summaries, serial logs, six QMP screenshots per run, and
`bios-64-01-initial.ppm` (a PNG rendering of that capture is also available in
the same directory). The final runner summary records BIOS and UEFI as passed.

## Limitations and carried-forward safety findings

This is a two-client desktop foundation: windows are fixed and cannot be
dragged or resized; there is no app discovery, menu bar, dock, workspace,
animation, theme system, or GPU acceleration. The example protocol is version 1
and is not yet a general-purpose desktop API. A protocol violation closes the
channel and removes the window; the kernel still has no general parent-to-child
force-termination syscall. Physical graphics and input hardware were not
tested. The atomic wait synchronization remains scoped to the current
single-vCPU IRQ-exclusion model.

No physical disk was accessed or overwritten, and no storage authorization or
image-building behavior changed. The carried-forward Phase 8B.5 finding remains
that the intended physical target lacks independently verified unique LU
identity; historical procedure and evidence remain in committed history, as
does the prior Phase 8G report at `15a0f55`.
