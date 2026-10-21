# Aero native desktop

Aero is Seyrix's only desktop environment. Chroma is permanently discontinued.
Phase 9F expands Aero UI, the reusable freestanding C++ library for native
Seyrix applications. It uses the Ring 3 shell, small C++ runtime, and copied
IPC transport. Aero remains the only desktop environment; Chroma remains
discontinued.

The compositor and clients are freestanding C programs built as static ELF64
ET_EXEC files. The compositor owns the existing graphics lease and IPC
channels. The kernel does not manage windows or composite pixels. No GPU,
shared surface, raw device interface, or new Ring 0 privilege is used.
Freestanding C++ is available to userspace applications only; kernel, graphics,
and syscall interfaces remain C.

## Process and capability model

The shell starts `aerocomp` through the ordinary spawn path, which carries the
existing graphics capability grant. The compositor queries the validated
display format and dimensions, creates a 256×128 XRGB8888 routine output
surface, a 512×128 horizontal damage-batch surface backed by the existing
768×512 private frame buffer, and a 12×14 cursor-damage surface, then starts
clients with `spawn_ipc`. Complete initial and resized window snapshots use a
temporary surface in the same bounded frame-surface class.

Each child receives only its moved private IPC endpoint and no graphics
capability. Both apps check that `gfx_acquire()` returns `-ACCESS`. Apps own
private pixel arrays in separate address spaces. IPC copies bounded messages;
no app can read another app's pixels, set global focus, or change stacking
order. The compositor assigns each window ID, position, stack order, focus,
and state.

The bounded application registry contains `/bin/aero-one`, `/bin/aero-two`, and
`/bin/aero-ui-demo`.
The compositor can run all three clients, launch them on demand, focus or
restore a running client's window, close it cooperatively, reap it, and launch
it again. Duplicate launch requests focus or restore the existing instance.
The launcher is a shell-owned popup; apps cannot add or impersonate registry
entries. Each window owns a bounded client pixel array. The compositor uses a
32 KiB composition tile for routine damage rather than a framebuffer-sized
buffer. The tile renderer supports displays up to 4096×2160. Ordinary surfaces
remain limited to 256×128. The explicit 768×512 frame-surface operation also
backs the horizontal damage batch; all live surfaces, including a temporary
complete window snapshot, remain within the four-slot limit.

## Desktop shell

The shell is statically linked into the Ring 3 compositor. It renders a
full-width top bar, centered floating Dock, pop-up menus, launcher, and native
icons in the existing tiled software renderer. It allocates no
framebuffer-sized surface and decodes no untrusted icon files. Shell hit
testing runs ahead of window hit testing, and shell chrome is composed after
windows, so windows cannot cover or receive clicks intended for these
controls. The work area reserves the menu bar and Dock. Dragging and fullscreen
bounds respect that work area; fullscreen geometry is saved and restored as
before.

The Dock has launcher, Aero One, Aero Two, and Aero UI Demo entries. It highlights the entry
under the pointer and shows an indicator while that application is running.
Clicking a running app focuses its visible window or restores its minimized
window. Closing or crashing an app clears its indicator after the process is
reaped. The launcher lists the three registered applications and supports mouse,
up/down selection, Enter, Escape, and outside-click cancellation. A failed
launch leaves the launcher open and shows a failure message.

The menu bar contains the Seyrix system menu, active app name, App and Window
menus, and a live count of running apps. System actions open the launcher,
focus the desktop, or request Aero shutdown. App actions focus or launch a
registered app, or request closing the active app. Window actions minimize,
restore the most recently minimized window, and cycle focus. The fourth System
menu item switches between Light Mode and Dark Mode. Menus dismiss on Escape or
an outside click. Status deliberately contains no fabricated clock, network,
battery, or audio state; no live API for those values is present in the current
ABI.

Super+L opens the launcher. This uses the verified HID usage values for the
left/right Super key and `L`; Tab remains window focus cycling and F9 restores
the most recently minimized window. Escape dismisses an open launcher or menu
and does not exit fullscreen. The shell consumes its own shortcut and popup
input before it can reach an application.

## Appearance, rendering, and damage

Window and pointer positions use absolute framebuffer-relative desktop
coordinates. Hit tests and rectangle calculations use widened signed
arithmetic before clipping. The compositor clips all changed regions to the
display and client buffers before indexing pixels. Client content can extend
across many composition tiles and overlapping windows can have different
sizes.

`appearance.c` owns the Light and Dark palettes and the 1×/2× metrics. Displays
below 1920 pixels wide use 1×; wider displays use 2×. Light Mode uses a soft
white window surface, cool-gray secondary panels, dark text, subtle borders,
and Seyrix blue accents. Dark Mode uses charcoal surfaces, soft lighter
panels, light text, and the same blue accent family. The compositor switches
tokens and repaints the desktop, Dock, menu bar, popups, frames, and shadows;
it does not invert existing pixels. No settings database is used.

`render.c` provides straight-alpha source-over blending, antialiased rounded
rectangles and rounded clips, three bounded shadow layers, and text drawing.
The primary output remains a 256×128 XRGB8888 tile. Each tile is painted from
the desktop through visible windows bottom-to-top, then shell chrome and one
cursor overlay. Pointer motion restores the old 12×14 composition region and
overlays the cursor in a 12×14 surface. Window movement and resize union the
old and new bounds, expand once by the maximum shadow extent, and enqueue that
damage in the same tile map. Client pixel messages accumulate at most eight IPC records per client
per compositor pass, union content damage, and mark a bounded per-client tile
map. Adjacent horizontal damage tiles are composed into one 512×128 region and
presented together; isolated damage still uses one 256×128 tile. The loop
returns to input dispatch after each region, so a large resize cannot hold the
input loop while the whole window is redrawn. Geometry and client damage share
a round-robin, deduplicated tile queue; client updates do not repaint an
unchanged shadow. The idle event loop
blocks on graphics and private IPC readiness. Fullscreen and appearance
changes use full-display damage passes.
There is no framebuffer-sized allocation, GPU path, real-time blur, or measured
FPS claim.

Window corners use a 9-pixel 1× radius and antialiased coverage. Rounded hit
testing matches the visible frame. The three traffic lights keep their close,
minimize, and fullscreen actions; their group sits inward from the rounded
resize corner so edge resizing stays reachable. Redraw composition starts
from the desktop and walks the stack for every tile, which clears stale corner
pixels and preserves correct overlap clipping.

## Fonts and icons

Inter is Aero's primary system typeface. The checked-in atlas contains Inter
Regular and SemiBold for printable ASCII, plus Noto Sans fallback glyphs for
U+00A0–U+00FF and U+FFFD. Each glyph uses a fixed 16×20, 4-bit coverage cell.
Coverage data is 61,120 bytes; advances add 382 bytes. Atlas data is compiled
and static, so text rendering allocates no font memory. Aero shell and Aero UI
use the same C renderer. The framework supports 14, 28, and 42 pixel integer-
scaled sizes and Regular/Semibold weights.

UTF-8 decoding and measurement are bounded. Unsupported valid code points,
malformed sequences, and missing glyphs use the replacement glyph. This
initial font subset has no shaping, kerning, bidirectional layout, or broad
Unicode coverage. The sources are the official [Inter v4.1 release](https://github.com/rsms/inter/releases/tag/v4.1)
and [Noto Sans v2.015 release](https://github.com/notofonts/latin-greek-cyrillic/releases/download/NotoSans-v2.015/NotoSans-v2.015.zip).
Their SIL Open Font License 1.1 files and required upstream notices are in
[`userland/aero/fonts/`](../userland/aero/fonts/). `tools/gen_aero_font.py`
generates the checked-in atlas deterministically from those TTFs using Pillow.
Normal builds consume the checked-in header; regeneration needs Python 3 with
Pillow. Maintainers can reproduce it with:

```powershell
python tools/gen_aero_font.py `
  --inter-regular userland/aero/fonts/Inter-Regular.ttf `
  --inter-semibold userland/aero/fonts/Inter-SemiBold.ttf `
  --noto-font userland/aero/fonts/NotoSans-Fallback.ttf `
  --output userland/aero/font_atlas.h
```

Dock and launcher icons use immutable, generated 24×24 straight-alpha
`0xAARRGGBB` pixels. The three resources occupy 6,912 bytes and are bilinearly
scaled with alpha preserved. Icon data is compiled into Aero; arbitrary file
decoding is not present. The interface can add icons for native applications
such as Orbit later without changing the pixel format.

## Native C++ applications

`scripts/Build-App.ps1` accepts either a C `.c` source or C++ `.cpp` source.
Both target the existing `x86_64-unknown-none-elf` ABI, ELF64 ET_EXEC loader,
syscall table, and userspace C ABI. For C++, the script uses Clang C++17 with
freestanding/no-hosted-library flags, `-fno-exceptions`, `-fno-rtti`, disabled
thread-safe local statics, and no aligned allocation. No Linux or Windows
runtime library is linked. C interfaces such as `seyrix/syscall.h` retain
`extern "C"` linkage when included from C++.

`userland/crt/cpp_start.S` calls `__seyrix_cpp_start`, C++ `main`, and
`__seyrix_cpp_finish` before the existing C `exit` syscall wrapper. The small
userspace-only runtime walks the static init/fini arrays, records at most 32
`__cxa_atexit` destructors, and provides `new`/`delete` over a fixed 16 KiB,
16-byte-aligned first-fit heap with coalescing. Larger bounded allocations use
tracked, reclaimable process regions. Allocation exhaustion, invalid frees,
and pure-virtual calls fail closed in that process. There is no standard
library, exceptions, RTTI, threads, unbounded heap growth, or kernel C++
initialization. The built `aero-cpp-test` exercises global construction,
inheritance, templates, stack RAII, heap deletion, the C syscall ABI, global
destruction, and a normal application return.

Native applications can opt into appearance reads with the private Aero IPC
capability `AERO_CAP_APPEARANCE`. After registration, an app sends the fixed
`AERO_MESSAGE_APPEARANCE_QUERY`; the compositor responds with the current mode
and eight palette colors. The capability grants read access to these tokens
only: it does not grant graphics ownership, shared memory, or authority to
change the system appearance.

## Aero UI C++ framework

Public headers are in `userland/libraries/aero-ui/include/aero/` and use the
`Aero` namespace. Include `<aero/aero.hpp>` and build with
`scripts/Build-App.ps1 -AeroUi`. The library provides `Application`, `Window`,
`Widget`, `Container`, vertical/horizontal `Layout`, `ScrollView`, `ListView`,
`Button`, `Label`, `TextField`, `Font`, `Theme`, and bounded software `Canvas`
APIs. The demo at
`userland/apps/aero-ui-demo/main.cpp` shows the construction pattern:

```cpp
Aero::Application app(AERO_APP_UI_DEMO);
Aero::Window *window = app.createWindow("Example", 640, 360);
Aero::Layout *root = app.make<Aero::Layout>(Aero::Direction::Vertical, 12, 8);
window->addChild(root);
// Add app.make<Aero::Label/Button/TextField/...>() children to root.
window->show();
return app.run();
```

`Application::run()` validates the inherited private channel, checks that the
graphics capability is denied, registers the app and its protocol
capabilities, performs the initial appearance handshake, creates one
compositor-owned window, and blocks on IPC. It dispatches at most one IPC
queue batch (bounded by `IPC_DEPTH`) before flushing damage. Close, resize,
focus, mouse, keyboard, theme, and disconnect messages are validated. The
compositor still owns global focus, stacking, pointer routing, window
movement/resizing, and display presentation.

Widgets are created with `Application::make<T>()`, which returns null and sets
`Error::AllocationFailed` when exhausted. Containers adopt children from the
same application and `removeChild` destroys an adopted child. The app tracks up
to 64 widgets, at most 16 children per container, and nesting no deeper than
eight containers. Subtree destruction clears focus, hover, and pointer capture;
destruction requested inside an event callback is deferred until dispatch
returns. Parentless roots are destroyed first at application exit, with a
bounded cleanup pass for remaining owned widgets. Freed blocks are reused and
large process-region allocations are released.

Window content can resize from 96×64 through 640×360. Its XRGB buffer is
allocated for the actual dimensions with overflow-checked sizing; resize keeps
the old buffer until the replacement is ready and frees it after the compositor
acknowledges the new dimensions. The UI runtime uses a 16 KiB coalescing heap
for small allocations and reclaimable page-backed process regions for larger
ones. The kernel limits processes to 1,536 owned pages and 32 regions. No
shared pixels, framebuffer lease, or direct device access is given to apps.
The widget destructor registry is process-local static storage because the
existing userspace thread stack is one page; it does not allocate from the
kernel or another process. The demonstrated UI app's `main` stack frame is
216 bytes with this layout.

`Layout` supports padding, spacing, minimum sizes, weighted flexible sizing,
nested arrangement, and resize-aware relayout. `ScrollView` clips content,
handles wheel input and a bounded vertical scrollbar; `ListView` holds up to 128
items of 63 bytes each and renders only visible rows, with mouse/keyboard
selection and appearance-aware focus/selection states. Both clamp offsets and
hit-test through their viewport. `Aero::Font::System()` supports 14/28/42 pixel
sizes and Regular/Semibold; unsupported sizes are invalid. `Aero::Theme` follows
compositor-provided appearance notifications, and apps cannot set system
appearance. `TextField` supports cursor placement, backspace/delete, Home/End,
Left/Right, shift-selection, and horizontal scrolling. Editing accepts an
ASCII subset; unsupported printable input becomes `?`, and full Unicode editing,
shaping, and bidirectional text are not implemented. Canvas clips are bounded
to 16 nested rectangles; drawing clips before pixel writes and uses deterministic
integer alpha blending. Text edits invalidate changed text and caret damage
rather than repainting the whole field.

## Window movement, resizing, and focus

A left press on a title bar raises and focuses that window, then stores the
pointer-to-window offset. Pointer movement preserves that offset. Dragging can
move a window partly offscreen, but keeps at least 32 title-bar pixels visible
and clamps the title bar vertically to the desktop.

The eight border and corner handles resize a window. Interactive client sizes
are bounded to 96×64 through 640×360. The compositor preserves the opposite
edge where possible and clips the result to the display. During a resize, the
current client buffer is scaled to the new content region. Clients that
negotiate resize support receive the final dimensions after button release.

Clicking a window raises it above covered windows. Only the focused visible
window receives keyboard presses. Tab cycles visible windows. Minimized
windows do not receive ordinary focus or input. Mouse events go only to the
topmost window under the pointer and use client-relative coordinates. Shell
popups and chrome have first claim on both pointer and keyboard input.

## Window controls

The title bar has red close, yellow minimize, and green fullscreen controls.

- **Red:** The compositor sends `CLOSE_REQUEST` to the app. A cooperative app
  responds with `CLOSED` and exits. A channel disconnect or user fault removes
  the window and reclaims the app's resources. The compositor does not kill a
  process through a privileged mechanism.
- **Yellow:** The compositor hides the live window and transfers focus. Press
  F9 to restore the most recently minimized window and focus it. The Dock also
  restores that app when its entry is clicked.
- **Green:** The window fills the desktop display. The renderer scales the
  existing client buffer to the full content region and preserves the prior
  geometry. The title bar remains visible so green can restore that geometry.
  This is an interim fullscreen state, not a separate Space.

The demo clients also use Escape to request their own orderly closure. Aero
Two's F12 handler deliberately faults that process for crash-containment tests.

## IPC protocol version 1

Transport uses the existing copied `ipc_message` record: version 1, a
256-byte payload, and a 272-byte record. Aero payloads carry protocol version
1 and fixed-width fields. The compositor validates transport headers, exact
control-message sizes, capabilities, app and window IDs, pixel offsets and
counts, resize serials, dimensions, reserved fields, and exact pixel-message
lengths before changing state.

| Message | Direction | Payload and effect |
| --- | --- | --- |
| `REGISTER` / `REGISTERED` | app ↔ compositor | Establishes the private channel and app ID. The former reserved field now carries capability bits; zero remains valid for older Phase 9A clients. |
| `CREATE` / `CREATED` | app ↔ compositor | Requests client dimensions; response supplies a compositor-assigned window ID. |
| `PIXELS` | app → compositor | Window ID, flat pixel offset, and up to 60 XRGB8888 pixels. Each span must fit the current client buffer. |
| `PIXEL_RUNS` | app → compositor | Bounded row-local run-length encoded XRGB spans; used only when smaller than raw pixels. |
| `READY` | app → compositor | Completes initial presentation only after every client pixel has been verified as received. |
| `FOCUS` | compositor → app | Reports whether the assigned window owns keyboard focus. |
| `KEY` | compositor → app | Sends a keyboard usage and press state only to the focused app. |
| `MOUSE` | compositor → app | Sends a hit-tested client-relative mouse event. |
| `CLOSE_REQUEST` / `CLOSED` | app ↔ compositor | Supports both app-requested and compositor-requested orderly closure. |
| `RESIZE` / `RESIZE_ACK` | compositor ↔ app | Negotiated client resize. Each 16-byte payload carries version, dimensions, window ID, and a serial. |
| `APPEARANCE_QUERY` / `APPEARANCE` | app ↔ compositor | Capability-gated read of the current mode and palette colors; fixed 36-byte response. |
| `TITLE` | app → compositor | Capability-gated fixed 72-byte printable-ASCII title update. |
| `RESIZE_REJECT` | app → compositor | Capability-gated response when the client cannot allocate the requested resized buffer. |

`REGISTER` capability bit `AERO_CAP_RESIZE` (`0x00000001`) enables `RESIZE`.
The app sends a matching `RESIZE_ACK` before sending pixels for the new
dimensions. FIFO delivery keeps earlier pixel messages valid under the old
dimensions. The compositor validates the serial and exact requested geometry
before switching the accepted client buffer size. Older clients with no
resize capability still work; the compositor scales their fixed buffer during
geometry changes.

`AERO_CAP_APPEARANCE` (`0x00000002`) enables `APPEARANCE_QUERY`; a query
before registration, without the capability, or with malformed fields is a
protocol error. Existing C clients register only the resize capability and
continue using their previous messages unchanged.

`AERO_CAP_TITLE` (`0x00000004`) enables `TITLE` (`0xA910`). The request
contains protocol version, compositor-assigned window ID, a 0–63 byte title,
NUL termination, printable ASCII, and zeroed reserved bytes. The compositor
validates the exact structure, capability, window ID, length, terminator,
reserved data, and character range. This extension is additive to protocol v1;
older clients keep their prior capability mask and messages unchanged. Title
updates are accepted by the updated compositor only. No existing field was
reinterpreted.

`AERO_CAP_PIXEL_RUNS` (`0x00000008`) negotiates `PIXEL_RUNS`; decoded spans
must stay inside one row and the current client buffer. `AERO_CAP_RESIZE_REJECT`
(`0x00000010`) lets clients reject an unallocatable resize and retain the
previous valid dimensions. Both are additive to protocol v1.

Initial presentation uses an implicit commit barrier rather than another
message round trip: the window remains hidden while bounded raw/run updates
arrive. The compositor tracks exact pixel coverage, rejects duplicate `READY`
or incomplete coverage, then composes the full client image with its rounded
frame, shadow, controls, and current appearance into the bounded frame surface
and submits it once. IPC and mouse input remain serviced in batches of at most
eight messages per client and four input events per loop while the hidden image
arrives. An interrupted or malformed client is removed without exposing its
partial buffer. This guarantees coherent compositor presentation; it does not
provide vertical-blank or physical scanout synchronization.

Routine IPC sends use additive `IPC_SEND_BATCH`/`IPC_RECEIVE_BATCH` operations
that atomically copy one through eight complete v1 records. The legacy
single-message operations and 272-byte record are unchanged. Batches reduce
syscall crossings while the compositor still yields to input after bounded
work. Pixel run encoding further reduces payload bytes for repeated colors;
high-entropy images can use raw spans instead.

Each client may create one compositor-assigned window. The protocol carries no
application pointers. The compositor masks the unused high byte of each XRGB
pixel. A malformed message disconnects that app and removes its window without
affecting the compositor or other client.

## Blocking, lifecycle, and recovery

The compositor uses `gfx_wait_any_set()` to atomically wait for graphics input
or up to three private app endpoints. It processes at most eight messages from
each ready endpoint before draining at most four graphics events per loop, so
continuous client traffic cannot monopolize input handling. At most two
adjacent damage tiles are composed between input drains; when local damage remains, the loop
polls ready IPC and input without blocking before composing the next tile.
It blocks while idle rather than polling. Client sends are nonblocking so a
stopped or full client queue cannot stall the compositor. Aero UI blocks on
app IPC and dispatches up to eight queued messages before one redraw pass,
coalescing widget damage within the existing bounded queue. Disconnected
channels are retired after queued messages drain. The wait-set grew from two
to three handles to match the three-client registry. The kernel reads only the
counted handle prefix, so existing two-handle callers remain compatible and no
syscall number or IPC protocol changed.

After all clients exit, the compositor releases and reacquires the graphics
lease, verifies all four surface slots and the `-NOSPC` limit, and checks that
IPC endpoints, handles, queued messages, and waiters are reclaimed.

## Build and verification

Build the Aero image at the canonical ISO path and run Phase 9E acceptance:

```powershell
./scripts/Build-Phase9A.ps1
./tests/Phase9E.ps1
```

To launch Aero interactively in a visible QEMU SDL window, use the existing
Aero-enabled ISO:

```powershell
./scripts/Run-Aero.ps1
```

The launcher prints its complete QEMU command and starts q35/TCG by default
with the same xHCI controller, USB keyboard, and USB mouse used by the automated
tests. To try Windows WHPX acceleration, pass `-Accel whpx`. At the Seyrix
shell, enter `aerocomp` to start the desktop. If the ISO is missing, run
`./scripts/Build-Phase9A.ps1` first.

The runner executes Phase 9D's host regressions, production Aero UI framework
checks, and the 64, 128, and 256 MiB BIOS plus 128 MiB UEFI QEMU matrix. QEMU
uses one vCPU, q35/TCG, virtual xHCI keyboard/mouse, and no physical disks.
QMP exercises existing Aero controls and clients plus the C++ demo's widget
rendering, input, resizing, appearance propagation, close, and resource
cleanup. Screenshot pixel assertions and serial/PMM evidence are stored under
`build/verification/phase9e/`; older Phase 9B/9D evidence remains in its
original directories.

Physical graphics and input hardware remain untested. The launcher uses an
explicit three-app registry rather than filesystem discovery. Text editing is
ASCII-subset only; custom fonts, shaping, arbitrary font sizes, GPU
acceleration, and hardware status APIs are not part of this phase. Real-time
blur, user-selectable scale, Dock magnification, and minimize animations also
remain out of scope.

## QEMU pointer scaling

`Run-Aero.ps1` uses the GTK display with zoom-to-fit and aspect-ratio locking.
QEMU's SDL backend scales relative X and Y input independently by host-window
and guest-surface dimensions. A resized SDL window with a different aspect
ratio can therefore change pointer sensitivity by axis. Keep the GTK aspect
ratio option enabled when testing relative USB mouse input. This affects the
host-to-QEMU input conversion; Seyrix consumes signed boot-mouse deltas and
moves the cursor in framebuffer pixels.

For bounded pipeline diagnostics, build with
`.\scripts\Build-Phase9A.ps1 -LogLevel Trace`, launch with
`.\scripts\Run-Aero.ps1 -Accel whpx`, then run `aerocomp --mouse-diag` at the
shell. The serial log records up to 32 non-idle raw HID reports and signed
values, kernel deltas and cursor positions, and compositor event deltas and
final cursor positions. Normal Info builds do not emit these diagnostics.

## Coherent resize frames

Clients that advertise `AERO_CAP_RESIZE_FRAME` use the resize serial as their
frame generation. Pixel headers carry that generation in the two halfwords
that older protocol clients leave zero. The client sends `RESIZE_ACK`, then
the replacement pixel spans, then `RESIZE_FRAME_READY` with the same serial
and dimensions.

The compositor allocates a bounded staging buffer before requesting a resize.
It leaves the last committed pixels and dimensions visible while it validates
and applies replacement spans to staging. Duplicate spans do not increase
coverage. An obsolete generation cannot update the visible buffer. Completion
is accepted only for the active resize serial and dimensions after every
pixel is covered. The complete staging image is then copied to the committed
window buffer and its temporary allocation is released.

The compositor composes the complete visible window bounds, including the
desktop, shell, other windows and cursor, into its existing bounded frame
buffer and submits that image with one graphics presentation. It does not
present resized client tiles while the client frame is arriving. If either
side cannot allocate its replacement buffer, the client rejects the resize
and the compositor keeps the previous complete frame. A client that exits
during assembly has its compositor staging allocation released during
disconnect cleanup.
