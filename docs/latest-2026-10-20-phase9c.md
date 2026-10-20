# Phase 9C — Aero Desktop Shell

## Delivered

Added a functional, compositor-owned desktop shell to the existing Ring 3 Aero
compositor. The shell renders a persistent top menu bar, centered bottom Dock,
native-drawn app icons, running indicators, popup menus, and a selectable
application launcher. Shell drawing uses the existing clipped tiled software
renderer; shell state is separate from the window and client state.

The bounded launcher registry contains `/bin/aero-one` and `/bin/aero-two`.
Applications launch through the existing `ipc_pair_create` and `spawn_ipc`
interfaces. Repeated launches focus or restore an existing instance. The
compositor updates Dock state on spawn, close, process exit, and user fault.
The system menu can request cooperative shutdown. The menu bar exposes system,
active-app, App, and Window menus, with launcher, focus, minimize, restore,
focus-cycle, and close actions. Super+L opens the launcher; Escape dismisses a
popup; Tab and F9 retain their prior window behaviors.

The work area reserves the top menu bar and Dock from ordinary window movement
and fullscreen geometry. Shell hit testing precedes window hit testing, and
shell rendering overlays client windows. Fullscreen saves and restores the
original window geometry. Existing close, resize, drag, focus, and crash
containment behavior remains in the compositor.

## Architecture and interfaces

- New `userland/aero/shell.h` and `shell.c` define bounded shell state,
  rendering, geometry, hit testing, popup behavior, and keyboard input.
- `userland/aero/core.h` and `core.c` add the desktop work area, per-window
  restore helper, and cursor composition hook. Window management remains in
  the existing compositor core.
- `userland/apps/aerocomp/main.c` owns app registry and lifecycle, shell
  actions, launch errors, window ownership, app IPC, and process reaping.
- `tests/phase9a_qemu.py` selects a Phase 9B compatibility mode for its visual
  regression and maps the minus key correctly for QEMU keyboard input.
- `tests/aero_shell_host.c`, `tests/phase9c_host.py`, and
  `tests/Phase9CHost.ps1` test deterministic shell input, window lifecycle,
  work-area, and clipped rendering behavior.
- `tests/phase9c_qemu.py` and `tests/Phase9C.ps1` exercise real registered app
  launches and lifecycle in QEMU alongside host regressions.
- `docs/aero-compositor.md` documents shell behavior and the bounded app model.

No kernel, process-spawn, ELF loader, IPC protocol, graphics ABI, or capability
grant changes were needed. Each registered app receives only its private IPC
endpoint. Applications remain in Ring 3 and cannot claim shell controls, set
focus or stacking, access another process's memory, or inherit compositor
graphics access. Existing strict IPC validation and compositor-owned cleanup
remain in force. The shell uses a two-channel wait set and the existing
blocking `gfx_wait_any_set()` call; it adds no polling loop or general service
manager.

## Verification

Executed deterministic host suites with `tests/Phase9C.ps1 -HostOnly`, which
also runs the Phase 9B host, graphics/wait, and IPC regression suites. The Aero
shell host checks passed for Dock hit testing and launch requests, menu and
launcher input/cancellation, work area, restore/focus behavior, repeated
window lifecycle, and clipping guards.

Executed Phase 9C in QEMU at 1280×800 with the existing xHCI keyboard and mouse
configuration. All requested profiles passed:

| Profile | Result | PMM pages before/after | Child processes created / terminated / reaped | Open handles at end |
| --- | --- | ---: | ---: | ---: |
| BIOS, 64 MiB | Pass | 14,796 / 14,796 | 6 / 6 / 6 | 0 |
| BIOS, 128 MiB | Pass | 31,147 / 31,147 | 6 / 6 / 6 | 0 |
| BIOS, 256 MiB | Pass | 63,849 / 63,849 | 6 / 6 / 6 | 0 |
| UEFI, 128 MiB | Pass | 19,138 / 19,138 | 6 / 6 / 6 | 0 |

Each profile also ended with zero process slots, zero compositor/shell status,
zero invariant failures, one intentionally faulted user app, and identical
PMM baseline and final counts. The QEMU flow launches both real native apps,
checks duplicate launch behavior, minimizes and restores an app from the Dock,
drags/resizes/fullscreens windows, opens and dismisses menus, invokes the
Super+L launcher, crashes Aero Two while Aero One remains available, then
closes and relaunches both apps. It verifies process termination and reaping,
graphics cleanup, IPC cleanup, and return to the shell.

Screenshot and pixel evidence is saved in
`build/verification/phase9c-smoke/`. For BIOS 64 MiB, representative captures
are `bios-64-shell-01-desktop.ppm`, `bios-64-shell-02-launcher-open.ppm`,
`bios-64-shell-03-one-launched.ppm`, `bios-64-shell-05-one-dock-restored.ppm`,
`bios-64-shell-13-menu-open.ppm`, and `bios-64-shell-17-two-crash-cleanup.ppm`.
Equivalent captures and a JSON result with pixel checks and resource counts are
present for each QEMU profile. Phase 9B visual regressions passed in BIOS at
64, 128, and 256 MiB and UEFI at 128 MiB. Phase 9A host/QEMU regressions were
retained and passed through the Phase 9B compatibility path.

`scripts/Run-Aero.ps1` required no change; its established q35/xHCI USB keyboard
and mouse setup remains intact. Automated QEMU interaction uses QMP event
injection to exercise the same graphics input ABI. The desktop shell and
registered launch path ran in QEMU; no physical hardware result is claimed.

## Build artifact limitation

The changed Aero ELF compiled successfully. The final full image build validated
the temporary ISO, but publishing it to the canonical `build/seyrix.iso` path
failed because a QEMU run still had that ISO open. A retry encountered the
existing `build/.seyrix.iso.tmp`; automatic command review blocked both the
attempt to replace the canonical ISO from that temporary file and the attempt
to remove the temporary file. Neither action was forced. The Phase 9C QEMU
matrix ran against the existing canonical ISO, whose captured shell behavior
matches this implementation. The validated temporary ISO remains for manual
review; a fresh canonical ISO publication is unverified.

No physical disks were accessed. No commits were pushed.

## Known limits

- The explicitly bounded registry supports Aero One and Aero Two only; there
  is no filesystem discovery, package manager, or arbitrary executable launch.
- There is no window-space management, clock, or fabricated network, battery,
  or audio status. Existing APIs do not provide live system status values.
- Shell host rendering tests use fixed tile buffers and canaries; QEMU visual
  testing was performed at 1280×800. Other framebuffer sizes are bounded by
  the existing compositor limits but were not boot-tested.
- Physical graphics/input hardware was not tested.
- Final canonical ISO publication remains unverified as described above.
