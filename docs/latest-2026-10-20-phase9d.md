# Phase 9D — Aero Visual Foundation and Native C++ Preparation

**Status: verified in host tests and QEMU; canonical ISO published.**

## Delivered

Aero remains the only desktop environment and its compositor remains C in Ring 3. This phase adds a shared appearance palette, bounded software-rendering primitives, rounded window frames and shadows, antialiased font-atlas text, static alpha icons, and a capability-gated appearance query. The existing tiled composition, graphics lease ownership, shell actions, client IPC, and C application ABI remain in place.

Native freestanding C++ applications now build through the existing x86-64 ELF64 ET_EXEC pipeline. A small userspace-only runtime handles static initialization/finalization and bounded allocation. The included C++ test runs from the Phase 9A image and returns normally after verifying its destructors.

## Architecture and changed files

- `userland/aero/appearance.{h,c}` centralizes Light/Dark color tokens, 1×/2× interface metrics, and the display-width scale choice. The compositor starts in Light Mode. Use **Seyrix menu → Toggle Dark Mode** or **Toggle Light Mode** to switch; the desktop, menu bar, Dock, popups, window frames, and shadows repaint together. Appearance is not persisted across reboot.
- `userland/aero/render.{h,c}` supplies bounds-checked straight-alpha source-over blending, antialiased rounded rectangles and clips, bounded soft shadows, and atlas text. `userland/aero/core.{h,c}` uses rounded bounds in hit testing and damage geometry. `userland/aero/shell.{h,c}` uses the shared tokens, metrics, and icons. `userland/apps/aerocomp/main.c` owns palette changes, damage batching, and appearance IPC.
- `userland/aero/font_atlas.h`, `tools/gen_aero_font.py`, and `userland/aero/fonts/OFL.txt` provide the deterministic Noto Sans atlas and license. `userland/aero/icons.{h,c}` and `tools/gen_aero_icons.py` provide three bounded native icons for the launcher and apps.
- `userland/aero/protocol.h` defines the opt-in `AERO_CAP_APPEARANCE` read capability and fixed-size appearance query/update messages. The compositor only sends palette data to registered clients that request the capability; it does not grant graphics or memory access.
- `scripts/Build-App.ps1`, `scripts/Build-Phase9A.ps1`, and `scripts/New-Initramfs.ps1` add C++ compilation and package `/bin/aero-cpp-test`. `userland/crt/cpp_start.S`, `userland/libc/cpp_runtime.cpp`, and `userland/apps/aero/cpp-test.cpp` implement startup, the minimal runtime, and the sample app. `userland/linker.ld`, `kernel/include/seyrix/abi.h`, `userland/include/seyrix/syscall.h`, and `userland/libc/include/seyrix/libc.h` preserve C linkage and C/C++ header compatibility.
- `tests/aero_host.c`, `tests/aero_shell_host.c`, `tests/cpp_host.cpp`, `tests/phase9c_host.py`, `tests/Phase9CHost.ps1`, `tests/phase9a_qemu.py`, `tests/phase9c_qemu.py`, and `tests/Phase9D.ps1` add focused renderer, shell, ABI, legacy interaction, and full acceptance checks.
- `docs/aero-compositor.md` documents the appearance and capability model, renderer, resource formats, C++ build and ABI boundaries, and current limitations. `scripts/Run-Aero.ps1` is unchanged; it retains visible SDL output with virtual xHCI keyboard and mouse devices.

The Phase 9C report was already committed at `ca0223369bc5975c7c8dadbc96cc6d759366b5ae`; its committed blob was verified before replacing the active report in the working tree. It remains available in Git history.

## Rendering, typography, and icons

The compositor still composes into one 128×64 XRGB8888 output tile (32,768 bytes) and presents affected tiles only. It uses no full-screen allocation, GPU path, or real-time blur. Rounded-corner hit testing matches visible coverage; tiled recomposition starts at the desktop and walks windows in stack order, which clears stale corners and clips overlapping windows. Window movement and geometry changes damage old/new bounds expanded for the shadow. Client pixel records are drained in a bounded batch of up to 64 and their content damage is unioned before redraw; the content path does not repaint unchanged shadows. The idle event loop continues to block on graphics and IPC readiness.

Noto Sans is rasterized to a static 4-bit coverage atlas: 96 glyphs (printable ASCII and U+FFFD), 16×20 cells, 15,360 coverage bytes plus 96 advances (15,456 bytes total). UTF-8 decoding is bounded, with unsupported or invalid glyphs replaced by U+FFFD. The atlas is generated from an OFL-licensed Noto Sans TTF; the full TTF is not part of the runtime image. Keep the SIL Open Font License 1.1 notice and Noto attribution when redistributing the font or derivatives.

Icons are immutable 24×24 straight-alpha `0xAARRGGBB` resources. Three icons occupy 6,912 pixel bytes, preserve transparency, and are compiled into the compositor; arbitrary icon files are not decoded. The shared resource representation can serve later native apps, including Orbit.

## Native C++ toolchain and limits

The build uses Clang C++17 for `x86_64-unknown-none-elf`, the current ELF loader and syscall ABI, with freestanding flags, no hosted C++ headers/runtime, exceptions, RTTI, thread-safe statics, aligned allocation, Linux runtime, or Windows runtime. Existing C applications keep the C startup path. C-compatible headers expose syscall and libc declarations with `extern "C"`; the kernel and syscall interfaces remain C.

The C++ startup calls static constructors, `main`, static finalizers, registered destructors, then the existing C `exit`. The userspace runtime contains a fixed 16 KiB, 16-byte-aligned first-fit heap with coalescing and a 32-entry destructor registry. Allocation exhaustion, invalid/double frees, registry overflow, and pure-virtual calls trap within the process. The C++ application demonstrates global and object construction/destruction, inheritance, templates, stack RAII, heap `new`/`delete`, a C ABI syscall call, and successful return. It uses 7 page-rounded ELF load pages (28 KiB); the ELF file is 15,696 bytes. Runtime heap capacity is bounded per C++ process; no kernel C++ runtime or initialization was added.

## Resource and performance findings

- The maximum compositor client pixel storage is two 640×360 32-bit buffers: 1,843,200 bytes total. Together with the output tile, the renderer does not allocate storage proportional to display resolution.
- The validated compositor ELF maps 477 pages (1,953,792 bytes, including both bounded client buffers); its ELF file is 83,952 bytes. The font and icon runtime resources total 22,368 bytes. The C++ runtime contributes a fixed 16 KiB heap plus its small static tables.
- BIOS QEMU at 64 MiB completed the full shell and lifecycle run. Across all four Phase 9D QEMU configurations, process cleanup restored the PMM frame count exactly to baseline; all 7 created processes were reaped, all handles were closed, and there were zero invariant failures. One deliberate Aero Two user fault was contained in each run.
- Rendering work is bounded by the tile dimensions, clip stack depth, fixed glyph atlas, and shadow extent. Dirty client messages are coalesced in groups of at most 64. Movement/resize was exercised by QMP in the screenshot run. No cycle, FPS, or latency measurements were collected, so none are claimed.

## Verification

Host acceptance passed with `tests/Phase9D.ps1 -HostOnly`. This includes Phase 9B host regressions, existing Phase 9C shell checks, the new blend/rounded clip/shadow/text/missing-glyph/icon/palette/damage/overlap checks, and a freestanding C++ host ABI/lifetime test. A separate legacy Phase 9B BIOS 64 MiB QEMU run also passed its focus, overlap, drag, resize, fullscreen, minimize/restore, crash containment, and resource-recovery checks.

Full `tests/Phase9D.ps1` passed. The QEMU matrix used one vCPU, TCG, virtual xHCI keyboard and mouse, and no physical disks:

| Boot | RAM | Result | PMM free frames before → after | Reaped / created | Invariants |
|---|---:|---|---:|---:|---:|
| BIOS | 64 MiB | PASS | 14,785 → 14,785 | 7 / 7 | 0 failures |
| BIOS | 128 MiB | PASS | 31,136 → 31,136 | 7 / 7 | 0 failures |
| BIOS | 256 MiB | PASS | 63,838 → 63,838 | 7 / 7 | 0 failures |
| UEFI | 128 MiB | PASS | 19,127 → 19,127 | 7 / 7 | 0 failures |

Every Phase 9D run booted Aero, launched and exited the native C++ sample, verified its global destructor marker, switched Light/Dark/Light, rendered the Dock and menu bar, launched and exercised both C apps, and checked resize, fullscreen toggle/restore, minimize/restore, crash cleanup, relaunch/close, IPC/graphics cleanup, and PMM recovery. QMP input used the virtual host keyboard/mouse devices. This is QEMU evidence; physical graphics/input hardware was not tested.

Screenshot and pixel-check evidence is under `build/verification/phase9d/`, including:

- `bios-64-shell-04-light-mode-restored.png`
- `bios-64-shell-03-dark-mode.png`
- `bios-64-shell-07-window-dark-mode.png`
- `bios-64-shell-81-resized.png`
- Per-configuration `*-shell-result.json`, serial logs, and PPM captures.

The canonical `build/seyrix.iso` was published through the existing same-directory temporary build, BIOS/UEFI El Torito validation, and atomic replacement workflow after confirming no QEMU process held the file. Final size is 5,562,368 bytes and SHA-256 is `F34C0574A96450F4F0E5D8C9EE987F243FB2EA291ED444F0EB6716AEA367AC64`. A final exclusive read succeeded; xorriso confirmed both BIOS and UEFI entries. The previously blocked Phase 9C temporary ISO was retained as `build/verification/phase9c-validated-iso-preserved.iso` rather than deleting diagnostic material.

## Known limitations

Text currently supports printable ASCII plus replacement glyph, without shaping, kerning, bidi, or general Unicode. Scale is selected automatically at 1920 pixels of display width; there is no user scale control. Icons are trusted compiled resources, not file-loaded resources. The C++ environment has no standard library, exceptions, RTTI, threads, over-aligned allocation, or growing heap. Appearance has no settings database and resets to Light Mode on reboot. Real-time blur, Dock magnification/animation, and GPU acceleration remain out of scope. Interactive SDL launch configuration was inspected and preserved; the automated runs used QMP rather than a manual user session.
