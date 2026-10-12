# Phase 8F physical mouse investigation — 2026-10-11

Physical mouse input: **PENDING**. Successful enumeration is not input acceptance.
The supplied observations contain no mouse-specific completion or report data.
The exact physical device behind the old generic retirement message cannot be
identified retrospectively; its identity and completion outcome require retesting.
No Phase 8G/9A work, physical storage authorization changes or physical disk writes.

## Findings and minimal fix

Confirmed compatibility defect: the mouse interrupt TD requested exactly three
bytes, and parsing required exactly three bytes. HID permits appended bytes after
the three-byte boot mouse prefix (USB-IF HID 1.12, Appendix B,
https://www.usb.org/sites/default/files/hid1_12.pdf). A compliant four-byte mouse
packet could overrun that TD. A non-success/non-short xHCI completion makes the
input device inactive; the topology worker then retires its slot and prints the
same generic detached message used for unplugging. This mechanism fits the
observations but is **not yet established as this PC's root cause**.

The fix requests the validated interrupt endpoint packet size (at most 1024 bytes,
within the private 4096-byte report page), accepts Success or Short Packet, checks
residual <= submitted length, and parses the first three received bytes when at
least three arrived. Appended bytes are ignored; no wheel/report-protocol feature
was added. Keyboard TD size and keyboard parsing remain unchanged. Transport
errors retain the existing fail-closed retirement and DMA quarantine behavior.

`Phase8F graphics released` is emitted only after the event loop receives a
pressed USB HID usage 20 (Q) and explicitly destroys/releases the display resources.
Removal merely queues a disconnect event and resets mouse buttons; it does not
exit the demo. Failure paths return a nonzero child status; deliberate K/fault
paths fault and invoke process cleanup. The supplied release message therefore
supports normal Q-event exit, not removal-driven exit or application failure.
Whether the Q event was intentional cannot be determined from the old log.

## Complete path reviewed

1. PCI IRQ selection remains MSI-X -> MSI -> routed INTx. Diagnostic polling and
   its bounded transition back to IRQ delivery remain intact. `drain_events`
   checks the event cycle, uses an acquire fence, copies the event, processes at
   most 64 events, acknowledges EINT/IP and advances ERDP/EHB. Controller-fatal
   status retains the existing disable/quarantine policy.
2. Transfer events route away from command/control/storage requests and stopped
   retirement events. HID matching requires occupied device, slot, endpoint DCI
   and exact outstanding report TRB address. Parent/root connectivity and hub
   suppression are checked before HID delivery.
3. HID configuration selects boot mouse class/subclass/protocol, SET_CONFIGURATION,
   mandatory SET_PROTOCOL(boot), optional SET_IDLE, interrupt-IN endpoint type,
   speed-specific interval and validated maximum packet. One report TD is armed.
4. Dedicated DMA pages remain resident on the x86 HHDM. Ring publication uses
   sfence before publishing cycle ownership; event consumption uses lfence before
   reading completion/report data. The HC owns the buffer until matching completion;
   parsing/graphics copying precedes rearming and doorbell. No DMA buffer is exposed
   to userspace. Stop Endpoint/Disable Slot and uncertain-DMA quarantine are retained.
5. Valid mouse reports call `graphics_mouse`, clamp coordinates to display bounds,
   and enqueue ordered movement/button transitions in the exclusive owner's bounded
   queue. Overflow increments drops and produces a later RESYNC. `GFX_EVENT` checks
   ownership and copies the event before consuming it. The demo polls events,
   checks sequence ordering, redraws the old/new cursor tiles and uses yellow for
   pressed buttons. Existing graphics host tests cover ownership, overflow/resync,
   failed usercopy, cleanup and clipping.

## Bounded diagnostics

New saturating per-device counters: arms, matching active completions, valid and
invalid reports, last completion code/residual, submitted length and last complete
boot prefix. Worker snapshots include PCI controller, VID/PID, slot, root port,
route, interface, endpoint, PORTSC, active state, endpoint state and IRQ/poll counts.
Three timed snapshots (roughly five seconds apart), plus at most one first-valid
and one first-invalid snapshot per attachment, can distinguish no reports from
bad reports even when movement begins later. Retirement prints identity/counters
once per object, including retained/quarantined objects. Root-topology retirement
also records its observed PORTSC/change flag when reached through that branch.
A retirement message describes software retirement, not proof of cable removal.

The ISR only updates counters; new detailed logs run in the sleeping worker.
Existing one-time interrupt milestones remain bounded. Graphics lease cleanup
logs report, queued/consumed mouse-event and queue-drop totals. The demo logs its
first consumed move/button/removal and explicit Q exit through WRITE_DEBUG (COM1).
Diagnostics do not add syscalls, change IRQ fallback or touch storage policy.

## Regression evidence

Final evidence: `build/verification/phase8f-mousefinal/` and
`build/verification/phase8f-mousefinal-ordinary/`.
Host tests exercise endpoint-sized TDs, three-byte Short Packet, four-byte and
full-eight-byte reports, signed deltas, buttons, bad reserved bits, fewer than
three received bytes, impossible residuals, rearming, singleton rejection and
DMA retirement/reuse. A negative-control DLL restores the old exact-three-byte
parser and fails the new extended-report regression; `negative-control.json`
records the failing assertion. USB topology/storage and console/graphics host
regressions run through Phase8FHost. QEMU checks actual pixels, mouse/button events,
removal without demo exit, replug, keyboard Q/C, faults, lease reuse and exact
PMM/process/handle recovery at 64/128/256 MiB plus an ordinary 128 MiB kernel.
This evidence does not substitute for physical report delivery.
Historical Phase 8 acceptance directories and physical payloads are retained.

## Exact physical retest

1. Use the new `build/seyrix-usb.img` via your existing USB flashing procedure.
   The agent creates only this workspace image file; it does not flash any disk.
   Boot the same UEFI PC with keyboard and mouse connected. Record mouse model,
   USB port/hub arrangement and whether the boot USB remains connected.
2. At the shell, move the mouse and press/release left, right and middle once;
   wait 20 seconds. Photograph the mouse diagnostic blocks (identity, completions,
   valid/invalid, code, residual, arms, ISR/poll counts), even if all counts are zero.
3. Run `graphicsdemo`. Avoid Q/C/K while testing. Move horizontally and vertically;
   verify the white cursor follows both directions. Press/release each button;
   verify the cursor turns yellow while pressed and white when released.
   Wait 20 seconds and note whether the application remains running.
4. If it exits spontaneously, record the exact console message/Child status and
   whether Q was pressed. If a retirement occurs, capture its identity/counters;
   do not infer that it was the mouse or that the cable disconnected.
5. Press Q deliberately to exit. Verify the shell accepts another command. With
   the demo closed, unplug only the mouse, wait two seconds, and photograph its
   retirement summary to collect final counters. Reconnect it, run graphicsdemo
   again, and repeat movement and all three button press/release checks.
6. If available, capture COM1 at 115200 baud for USER consumption/exit markers and
   graphics queue totals. Console photos still provide the device snapshots.
   Report movement/buttons PASS or FAIL, spontaneous exit behavior and the logs.

Acceptance remains **PENDING** until the user confirms real-hardware movement
and button input. Zero completions keeps transport/interrupt/connection hypotheses
open. Completion errors identify transport failure; valid reports with no consumed
mouse events localize downstream; consumed events with no visible cursor localize
rendering/application behavior. Do not enable any physical-storage write test.

Observed QEMU diagnostic example (128 MiB): mouse VID/PID 0627:0001,
PCI 00:03.0, slot 2, root port 6, interface 0, endpoint 81; eight completed
reports, eight valid, zero invalid, nine arms, four submitted bytes, completion
Success/residual zero and zero polled events. Removal was consumed while the
application continued. The first graphics lease logged nine queued and nine
consumed mouse events with zero queue drops. These are virtual-device observations.

## Final host preparation status

- PASS: production host regressions and old-parser negative control.
- PASS: 64/128/256 MiB graphics fixture and 128 MiB ordinary QEMU runs.
- PASS: INTx, MSI, MSI-X, hub hotplug and bounded polling-to-IRQ restoration.
- PASS: 128 MiB GPT/FAT32/EFI image and corrupted-image negative controls.
- PASS: image kernel and demo are byte-identical to the ordinary QEMU-tested payload.
- PENDING: physical mouse reports, identity of the original retired device, and
  user-confirmed real mouse movement/buttons.

Image: `build/seyrix-usb.img` (134217728 bytes).
SHA-256: `EE80C26A7AB4F1A324196A39583BF86FC898AF23AF64F1538EA2835A014902FB`.
Payload/evidence: `build/verification/phase8f-mousefinal/physical-payload/` and
`physical-image-manifest.json`. The prior USB image is retained as
`previous-physical-usb.img` with its original SHA-256
`06471AEC5A4F18F446985497865EFF72063E244F09B82CB787F5DE6422A6FED4`.
Use a USB boot keyboard for the graphics Q exit; PS/2 graphical key delivery
retains the existing Phase 8F limitation. WRITE_DEBUG markers also appear in the
retained console log on this build. The image-validation transcript retains an
initial default-profile (13-record) inspector invocation; the corrected
`Inspect-Initramfs.ps1 -Phase8F` validates all 14 records successfully.
The complete earlier Phase 8A–8E suites were not rerun in this investigation;
their historical acceptance evidence remains retained.
PASS: delivered raw USB image boots with UEFI in QEMU, USB-only keyboard shell and exact PMM recovery. The delivered image SHA-256 remained unchanged after the snapshot-mode test.

## Subsequent physical result and latency investigation

The user subsequently confirmed native graphics and physical USB mouse movement
and software cursor operation on the latest Phase 8F image. The historical
enumeration/movement investigation above is retained unchanged. The remaining
reported symptom is delayed cursor response followed by catch-up. See
[the Phase 8F latency investigation](phase8f-physical-mouse-latency.md) for the
new measurements, coalescing/rectangle changes, payload manifest and physical
retest instructions. Physical **latency** acceptance remains pending.
