# Phase 9E — Native Aero C++ UI Framework

**Status: PASS.** The freestanding C++ Aero UI library, Inter-based desktop typography, native demo, compatibility changes, host tests, BIOS/UEFI QEMU matrix, and canonical ISO were completed and verified on 2026-10-21.

## Architecture

Aero UI is a Ring 3, freestanding C++17 library at `userland/libraries/aero-ui/`. The kernel, syscall ABI, compositor, and existing C applications remain C. No kernel API, syscall, scheduler, or C++ kernel runtime was added. The framework uses the Phase 9D ELF loader, C syscall ABI, C++ startup/runtime, inherited private IPC channel, and Aero's existing copied-pixel protocol. Applications have no graphics lease, shared surface, framebuffer ownership, or direct device access. Chroma remains discontinued, and Orbit is not part of this phase.

The compositor remains authoritative for global focus, window stacking, mouse routing, window movement/resizing, shell controls, and display presentation. Aero UI routes delivered input to its own widgets, owns per-application widget focus/capture, paints through the existing C renderer, and tracks dirty rectangles. Its event loop uses blocking IPC receive, drains only a bounded IPC batch, and flushes invalidated content; idle operation does not busy-poll.

The app registry now contains Aero One, Aero Two, and Aero UI Demo. The C++ demo is packaged as `/bin/aero-ui-demo` and can be launched from the existing launcher or Dock. `scripts/Run-Aero.ps1` and its SDL/xHCI keyboard and mouse setup are unchanged.

## Public API and ownership

Include `<aero/aero.hpp>`. The main construction pattern is:

```cpp
Aero::Application app(AERO_APP_UI_DEMO);
Aero::Window *window = app.createWindow("Example", 640, 360);
Aero::Layout *root = app.make<Aero::Layout>(Aero::Direction::Vertical, 12, 8);
window->addChild(root);
// Create and add Label, Button, TextField, Container, or other Widget children.
window->show();
return app.run();
```

`Application::run()` validates the inherited channel and denied graphics capability, registers with Aero protocol v1, reads the compositor's initial appearance, creates the window, dispatches events, and returns a framework error on failure or disconnect. Window close requests complete through the existing cooperative close exchange. `Window` supports title updates, redraw requests, dimension queries, and resize notifications. The framework currently supports one window per application.

`Application::make<T>()` constructs widgets in the application-local arena and returns null with `Error::AllocationFailed` on exhaustion. A `Container` adopts children from the same application, and a widget can have only one parent. Teardown begins at parentless ownership roots and lets containers destroy live children; a regression test covers parents created before their children. Focus, hover, and pointer capture are cancelled as a widget is hidden, disabled, or destroyed. Parent depth is limited to eight and the destructor registry to 64 widgets.

The public controls are `Widget`, `Container`, vertical/horizontal `Layout`, `Button`, `Label`, and `TextField`. Layout uses preferred/minimum sizes, padding, spacing, and bounded stretch weights. Buttons track hover and pressed states, invoke callbacks only on an in-bounds release, and activate from keyboard focus with Enter or Space. Tab moves focus within the application. Text fields use a maximum of 64 bytes and support insertion, Backspace, Delete, and left/right cursor movement. Text editing is an ASCII subset; unsupported printable input is substituted with `?`.

`Canvas` wraps Aero's existing software renderer for filled/rounded rectangles, lines, text, clips, alpha blending, and trusted in-memory icon/image blits. Its pixel pointer is caller-owned. Geometry and image dimensions are bounded and validated before rendering; clips are limited to 16 nested rectangles. Widgets invalidate their damage rectangles, which are unioned before pixel updates are sent.

## Font and theme

Inter is now Aero's default system UI font, shared by shell and framework. The bundled Inter v4.1 Regular and SemiBold sources are from the [official Inter release](https://github.com/rsms/inter/releases/tag/v4.1). The fallback is Noto Sans v2.015 from the [official Noto Sans release](https://github.com/notofonts/latin-greek-cyrillic/releases/download/NotoSans-v2.015/NotoSans-v2.015.zip). Their upstream copyright notices and SIL Open Font License 1.1 texts are preserved in `userland/aero/fonts/Inter-OFL.txt` and `userland/aero/fonts/OFL.txt`.

The generated 16×20 4-bit atlas contains Inter printable ASCII in Regular and SemiBold and Noto fallback coverage for printable ASCII, U+00A0–U+00FF, and U+FFFD. It occupies 61,120 coverage bytes plus 382 advance bytes (61,502 bytes total) and is compiled into the existing C renderer; runtime rendering allocates no font memory. `Aero::Font::System()` supports integer-scaled 14, 28, and 42 pixel sizes and Regular/Semibold weights. Arbitrary font sizes, shaping, kerning, bidirectional text, and broad Unicode coverage are not implemented. `tools/gen_aero_font.py` produces deterministic output from the bundled fonts; normal builds use the checked-in atlas, while regeneration requires Python 3 and Pillow.

`Aero::Theme` follows the compositor's existing versioned v1 appearance handshake and notifications. Light and Dark semantic colors stay compositor-authoritative; applications cannot set the system appearance. No persistent settings were added.

## Memory and bounds

- The framework widget arena is a fixed 16 KiB, 16-byte-aligned monotonic allocator with a 64-entry destructor registry. It reports exhaustion and does not reuse destroyed-object space before exit.
- The pre-existing userspace C++ runtime still has its separate 16 KiB heap and 32-entry static-destructor registry. Exceptions and RTTI remain disabled, and no hosted C++ standard library is required.
- The single supported window uses a fixed 640×360 `uint32_t` pixel buffer (921,600 bytes). Resizes reuse it; drawing performs no per-widget heap allocation. A full-size redraw is bounded to 3,960 IPC pixel messages at 60 pixels per message.
- The atlas is 61,502 bytes. `build/aero-ui-demo.elf` is 125,384 bytes and the loader maps 260 pages (1,064,960 bytes, including the fixed pixel buffer and image sections). The demo booted and completed the interaction run at 64 MiB.
- Font text input/drawing is bounded to 1,023 bytes per call. The C renderer clips before writes and uses deterministic integer alpha blending. Window content is bounded to 96×64 through 640×360.

The framework does not measure cycles, frame rate, or input latency. No such figures are claimed. QEMU uses software emulation; no physical graphics or input hardware was tested.

## IPC compatibility and security

Protocol version remains 1. The only new request is a fixed 72-byte `AERO_MESSAGE_TITLE`, guarded by opt-in `AERO_CAP_TITLE`. It carries its version, bounded length (maximum 63), window ID, and terminated title. The compositor validates registration/capability, message size, version, ID, and termination before applying it. Existing v1 fields are unchanged; clients that do not request the title capability retain their existing behavior and default titles. Appearance continues through the existing fixed-size handshake/update.

The compositor still validates the inherited per-client channel and capabilities, receives copied IPC pixel chunks, and owns every global window/input decision. Updated compositors continue to accept older v1 clients that omit the title capability; Aero UI clients request the new capability and therefore require the updated compositor. The framework adds no shared memory, cross-process memory access, device access, privilege escalation path, or Ring 0 code. It checks that its graphics capability is denied before registering.

## Aero UI Demo

The demo uses only the public framework API. It presents an Inter title and heading, labels, a focusable text field, vertical and horizontal layouts, two buttons, and a custom Canvas drawing. One button changes the message label; the other clears the field and returns focus to it. QMP interaction exercised mouse and keyboard use, release outside a button, resizing, both appearances, cooperative close, and resource cleanup.

## Verification

Commands run:

```powershell
.\tests\Phase9EHost.ps1
.\tests\Phase9E.ps1
```

The full runner passed the retained Phase 9D production host regressions and Phase 9E production framework tests. A final standalone Phase 9E host rerun also passed after adding an explicit focused-button Enter activation check. Host coverage includes registration and shutdown, denied graphics capability, missing channel and failed registration, malformed IPC, widget ownership/destruction order, allocation failure, layout geometry, pointer capture/release, keyboard focus and button activation, bounded text editing, font measurement and rendering, Noto fallback, canvas clipping/blending, resize acknowledgements, redraw bounds, and cleanup.

The full QMP test matrix passed at 1280×800 with one vCPU, q35/TCG, xHCI keyboard/mouse, and no attached physical disks:

| Boot mode | Memory | Result | PMM frames before → after | Open handles | Process slots | Created → reaped | Invariant failures |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| BIOS | 64 MiB | PASS | 14,741 → 14,741 | 0 | 0 | 8 → 8 | 0 |
| BIOS | 128 MiB | PASS | 31,092 → 31,092 | 0 | 0 | 8 → 8 | 0 |
| BIOS | 256 MiB | PASS | 63,794 → 63,794 | 0 | 0 | 8 → 8 | 0 |
| UEFI | 128 MiB | PASS | 19,084 → 19,084 | 0 | 0 | 8 → 8 | 0 |

Each run contained one intentional Aero Two user fault; it remained isolated. Aero One and Aero Two, launcher, Dock, compositor window controls, and C applications continued to work. The result JSON files and QMP PPM screenshots are in `build/verification/phase9e/`; representative demo captures include `bios-64-shell-72-aero-ui-demo-light.ppm`, `bios-64-shell-203-aero-ui-demo-dark.ppm`, `bios-64-shell-335-aero-ui-demo-keyboard-input.ppm`, `bios-64-shell-367-aero-ui-demo-updated-label.ppm`, `bios-64-shell-408-aero-ui-demo-resized.ppm`, and the corresponding `uefi-128-shell-71`, `uefi-128-shell-200`, `uefi-128-shell-330`, `uefi-128-shell-361`, and `uefi-128-shell-402` demo captures.

Independent pixel checks on each configuration's Light and Dark demo captures found 575/506 title pixels and 1,083/756 heading pixels, respectively, in the checked title and heading regions. This verifies visible Inter text in both appearances across all four configurations. The QEMU artifacts also record clean close, exact PMM recovery, zero final handles/process slots, and zero invariant failures.

The font generator was run twice with the bundled Python/Pillow runtime and produced identical atlas SHA-256 `9AD858B3AAC7459A995B0BC47FFBBBADCD241267C0EE4535FD30064427238A1E`.

## ISO and documentation

`.\scripts\Build-Phase9A.ps1`, as invoked by the full runner, rebuilt and validated the canonical BIOS/UEFI ISO at `build/seyrix.iso`. It contains the updated C compositor, Aero UI Demo, and existing native applications. Final artifact size is 5,736,448 bytes; SHA-256 is `68ED885202AD2366E896F219F897F662D7D114BC124D73C748CE171352598E7C`. No physical disks were attached, and ISO publication completed without a file lock.

Permanent architecture/API/font/build guidance is in `docs/aero-compositor.md` and `docs/build.md`. The Phase 9D active report was committed in Git history at `ed5a6e0` before its active working-tree copy was retired. This Phase 9E report uses the actual completion date and is the sole active `docs/latest-*` report.

## Limitations

One compositor window per application and three registered apps are currently supported. Widget memory and object count are fixed; destroyed widget slots are not reused before application exit. Text field editing is ASCII-only even though the font renderer includes a limited Latin-1 fallback. The framework does not provide arbitrary font assets, text shaping, image-file decoding, GPU rendering, persistent theme settings, or physical-hardware verification. No Orbit implementation was started.
