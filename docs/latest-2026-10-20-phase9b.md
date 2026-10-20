# Seyrix Phase 9B — Native Aero Window Management

Date: 2026-10-20
Result: **PASS**
Implementation commit: `f9069f0` (`desktop: implement Aero window management`)

The Phase 9A report is preserved in commit `723eaa4` (`desktop: implement first native Aero compositor`).

## Architecture

Extended the existing Ring 3 Aero compositor into a two-window manager. Aero keeps ownership of the existing graphics lease and 128×64 XRGB8888 output surface. The compositor renders through its 32 KiB tile and two bounded client buffers, each supporting up to 640×360 pixels. It does not allocate a screen-sized buffer or add kernel window-management, GPU, shared-surface, or raw-device interfaces. No kernel source changed.

Windows use framebuffer-relative coordinates and widened arithmetic for hit testing, geometry, clipping, and damage. The compositor redraws affected old and new regions after movement, resizing, focus and state changes. It composites visible windows bottom-to-top, clips client updates, and handles windows larger than one tile. Dragging preserves the title-bar grab offset and keeps enough title bar visible to recover an off-screen window. Eight edge and corner handles resize windows within 96×64 to 640×360 limits.

Focus and stacking remain compositor-controlled. Clicking raises and focuses the topmost window; keyboard events go only to the focused visible client, and pointer events go only to the topmost client under the pointer. Tab cycles focus. Red sends the existing orderly close request. Yellow minimizes; F9 restores the most recently minimized window. Green toggles fullscreen while retaining and restoring the prior geometry. Client disconnects and faults remove their windows and reclaim resources without terminating the compositor or other client.

## IPC and files

Protocol version 1 remains in use. The former `REGISTER` reserved field carries capability bits; `AERO_CAP_RESIZE` enables versioned `RESIZE` and `RESIZE_ACK` messages with dimensions, window ID, and serial. The compositor checks capability, serial, geometry, exact message size, IDs, offsets, and pixel counts. Older clients without resize capability remain supported through compositor-side scaling.

Implementation commit `f9069f0` updates `userland/aero/` and the Aero app/compositor entry points; Phase 9A build and host/QEMU runners; and the existing Aero compositor, native application, and IPC documentation. It adds `tests/Phase9B.ps1`. The prior active report was removed from the working tree only after its contents were verified in commit `723eaa4`.

## Verification

Final command: `pwsh -NoProfile -File tests/Phase9B.ps1`. It passed the Aero host suite, Phase 8F graphics/wait regressions, Phase 8G IPC regressions, native build, and actual QEMU runs. The canonical `build/seyrix.iso` was rebuilt. Host cases covered bounds, malformed pixels, multi-tile composition, drag offsets and boundaries, all resize handles and limits, stacking/focus, minimize/restore, fullscreen geometry, malformed resize acknowledgments, lifecycle/removal during interaction, and 500 repeated operation cycles.

| QEMU boot | Result | PMM free frames, baseline = final |
| --- | --- | ---: |
| BIOS, 64 MiB | PASS | 14,802 |
| BIOS, 128 MiB | PASS | 31,153 |
| BIOS, 256 MiB | PASS | 63,855 |
| UEFI, 128 MiB | PASS | 19,144 |

Each profile used q35/TCG, one vCPU, a virtual xHCI keyboard and mouse, no physical disks, and a 1280×800 framebuffer. Fifteen QMP screenshots per profile were checked for overlap and topmost selection, focus/input isolation, drag offset and old-region cleanup, resize notification and client content, fullscreen and geometry restoration, minimize/restore, and restored focus. Evidence, serial/QEMU logs, per-profile results, and `runner-summary.json` are in `build/verification/phase9b-final/`. Example captures include `bios-64-04-overlap-topmost.ppm`, `bios-64-08-drag-old-region.ppm`, `bios-64-12-resize-client-notification.ppm`, `bios-64-14-fullscreen.ppm`, and `bios-64-17-minimize-restore.ppm`.

Every profile ended with seven processes created, terminated, and reaped; six completed child waits; one contained user fault; zero process slots, open handles, or invariant failures; and matching PMM free-frame counts. Cleanup checks passed for graphics and IPC; the second compositor session closed normally. These results verify bounded resource recovery under QEMU and do not measure a frame rate.

## Interactive QEMU mouse follow-up

The existing generic `scripts/Run-Qemu.ps1` starts q35 but does not add the
explicit xHCI controller or USB mouse used by Phase 9B. That explains why its
interactive session did not provide the input path Aero expects. The automated
Phase 9B profile uses `q35,i8042=off`, `qemu-xhci`, `usb-kbd` on `xhci.0:1`, and
`usb-mouse` on `xhci.0:2`.

Added `scripts/Run-Aero.ps1`. It opens the current `build/seyrix.iso` in a visible
SDL window and uses that same QEMU device configuration. It prints the complete
QEMU invocation and the guest command `aerocomp`. A live launcher boot confirmed
the xHCI controller, HID keyboard, and HID mouse initialized and reached the
shell at 1280×800. No kernel, graphics IPC, input driver, or Aero compositor
implementation changes were needed.

The input path is covered by the existing Phase 9B QEMU interactions and the
Phase 8F graphics and USB mouse regressions: movement and button transitions
reach the graphics queue, are drained by Aero, drive its hit testing and window
gestures, and result in checked framebuffer changes. Kernel pointer coordinates
are clamped in framebuffer pixels; Aero uses the same coordinates for hit tests
and composition. The Aero host composition case now also checks that a pointer
update to `(850, 650)` produces the cursor raster at that exact framebuffer
coordinate.

After these changes, `pwsh -NoProfile -File tests/Phase9B.ps1 -EvidenceName phase9b-mouse`
passed: host suites plus BIOS QEMU at 64, 128, and 256 MiB and UEFI QEMU at
128 MiB. Evidence is in `build/verification/phase9b-mouse/`.

Windows UI capture timed out twice while the visible SDL guest was open, so an
automated host-pointer movement, press, and release check could not be completed.
The remaining manual check is to run `scripts/Run-Aero.ps1`, enter `aerocomp`,
then move and click the host mouse in the QEMU window and confirm the cursor and
Aero window controls respond. QMP injection remains limited to the regression
runner; ordinary interaction uses the QEMU window.

## Limitations and carried-forward safety findings

Physical graphics and input hardware were not tested. No FPS or input-latency measurements were collected. Verification covers the 1280×800 QEMU framebuffer and two demo clients. Aero still has no app discovery, Dock, menu bar, desktop switching, rounded corners, animations, or GPU acceleration. Fullscreen is an interim geometry-preserving state.

No physical disk was accessed or overwritten, and image-building behavior did not change. The Phase 8B.5 finding remains: the intended physical target lacks independently verified unique logical-unit identity. Its destructive storage procedure remains unauthorized and unrun; historical safety evidence is retained in Git history.
