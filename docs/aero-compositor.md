# Aero compositor

Phase 9A introduces Seyrix's first native graphical desktop process. Aero's
compositor and clients are freestanding C programs built as static ELF64
ET_EXEC files. The compositor runs at Ring 3 and uses the existing graphics,
process, and IPC ABIs; the kernel does not manage windows or composite pixels.
The normal image still boots to the native shell. Aero is launched explicitly
with `aerocomp` from a Phase 9A image.

## Process and capability model

The shell starts `aerocomp` through the ordinary spawn path, which carries the
existing graphics capability grant. The compositor acquires the single display
lease, queries the validated display format and dimensions, and creates one
128×64 XRGB8888 output surface. It then creates one private IPC pair per app
and starts `/bin/aero-one` and `/bin/aero-two` with `spawn_ipc`.

Each child receives only its moved IPC endpoint and no graphics capability.
Both apps check that `gfx_acquire()` returns `-ACCESS`. They have private
address spaces and private pixel arrays; IPC copies bounded messages and grants
no access to another process's memory. There is no shared surface, GPU access,
raw device interface, or kernel window manager.

## Composition and input

The compositor keeps two fixed window records and a small software stack. Each
window has an outer border, title strip, active/inactive colors, and client
pixels. The two demo clients render different XRGB patterns. A small cursor is
drawn over the top window. Tab cycles keyboard focus; a left click raises and
focuses the window under the pointer. Keyboard press events go only to the
focused app. Mouse move/button events go to the window under the pointer only
when the pointer is inside its client area. Escape asks the current app to
close. F12 in Aero Two deliberately faults that process for recovery testing.

The kernel permits at most 128×64 surface presentation and four surface slots.
The compositor keeps one 128×64 (32 KiB) scratch tile, composes each tile from
the desktop background and intersecting windows, then presents it through the
existing `GFX_PRESENT` call. Initial startup paints the display in tiles;
subsequent content, focus, pointer, and removal changes redraw only intersecting
tiles where practical. Window and tile intersection arithmetic is clipped
before indexing pixel memory. The pure composition core caps the display at
4096×2160, clients at 72×36, and tile storage at 128×64. The shipped apps use
48×24 client content. An unsupported display is rejected during startup.

## IPC protocol version 1

Transport uses the existing copied `ipc_message` record (version 1, 256-byte
payload, 272-byte total record). Aero message payloads carry protocol version 1
and fixed-width fields. The compositor assigns each channel an app ID and
validates the transport header, exact payload sizes, reserved fields, app/window
IDs, dimensions, offsets, and pixel counts before changing state. Malformed
messages close that app's channel.

| Message | Direction | Payload and effect |
| --- | --- | --- |
| `REGISTER` / `REGISTERED` | app ↔ compositor | Version, assigned app ID, and zero reserved fields establish the channel. |
| `CREATE` / `CREATED` | app ↔ compositor | Requested client width/height; response supplies a compositor-assigned window ID. |
| `PIXELS` | app → compositor | Window ID, pixel offset, count, then XRGB8888 pixels; at most 60 pixels per message. |
| `READY` | app → compositor | Window ID after its initial pixels are sent. |
| `FOCUS` | compositor → app | Window ID and current focus state. |
| `KEY` | compositor → app | Focused window ID, USB HID usage, and press state. |
| `MOUSE` | compositor → app | Window ID, client-relative coordinates, event type, buttons, code, and value. |
| `CLOSE_REQUEST` / `CLOSED` | app ↔ compositor | Window ID for orderly removal and acknowledgement. |

Registration is limited to the app ID assigned to that private channel. A
window may be created once per app. Client dimensions must fit the fixed bounds;
pixel spans must be nonempty, fit the 60-pixel chunk limit, match the exact
message size, and stay within the created surface. The compositor masks the
unused high byte of each XRGB pixel. No app-provided pointer is interpreted.

The protocol and composition core live in `userland/aero/`; the compositor and
clients are in `userland/apps/aerocomp/` and `userland/apps/aero/`.

## Blocking and lifecycle

The compositor's event loop calls `gfx_wait_any_set()` on its graphics lease
and up to two private app endpoints. This is the bounded multi-handle form of
`GFX_WAIT_ANY`: the kernel checks readiness, registers all waiters, and blocks
atomically, so an idle desktop sleeps without polling. It drains whichever
sources are ready. Client sends are nonblocking so a stopped or full client
queue cannot stall input. A closed peer is returned ready in set mode after its
queued messages drain; the compositor closes that channel, removes and redraws
its window, then reaps the child with `wait_nonblock()` after termination.

Normal app close, channel disconnect, and contained user faults all remove the
app's visible content without terminating the compositor. On compositor exit,
the demonstration checks that both children are reaped, IPC endpoints/handles/
messages/waiters are zero, and the display lease can be released and reacquired.
It verifies that four surface slots can be allocated and a fifth returns
`-NOSPC`, then releases the lease.

## Build and run

Build the explicit demo image and run the production host/QEMU acceptance matrix:

```powershell
./scripts/Build-Phase9A.ps1
./tests/Phase9A.ps1
```

The build reuses the canonical `build/seyrix.iso`; it does not change the normal
boot path. The test runner checks host-side protocol/composition and existing
IPC ownership, then runs BIOS QEMU at 64, 128, and 256 MiB plus UEFI at 128 MiB
when firmware is installed. It attaches only virtual devices and never accesses
physical disks. Detailed run evidence is recorded in the active engineering
report.

This milestone supports two fixed, non-movable windows, simple focus, and basic
client updates. It does not include a dock, menu bar, window dragging, resizing,
general-purpose app discovery, multiple workspaces, animations, GPU acceleration,
themes, or physical-hardware acceptance.
