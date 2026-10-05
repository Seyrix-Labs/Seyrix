# Physical boot visual check

The normal boot path now clears the selected framebuffer to black and draws:

```text
SEYRIX

Seyrix kernel successfully started.
Physical hardware boot test.
```

This indicates that kernel initialization reached owned paging, not that every
later self-test passed. COM1 remains the source of detailed Phase 0–4 diagnostics.
No physical-machine success is established by the QEMU checks.

## Files

- Added `kernel/drivers/framebuffer.c`: validation, mapping and boot-only drawing.
- Added `kernel/include/seyrix/framebuffer.h`: capture/draw interface.
- Modified `kernel/arch/x86_64/boot.c`: optional Limine framebuffer request and
  capture after the existing memory-map validation.
- Modified `kernel/arch/x86_64/paging.c` and `kernel/include/seyrix/vmm.h`: narrow
  supervisor writable/NX device-page mapping helper.
- Modified `kernel/core/main.c`: call the driver after `vmm_init()`.
- Modified `scripts/Build.ps1`: compile the driver using the existing C17 flags.
- Modified `tests/Smoke.ps1`: optional framebuffer expectations, no-VGA boot and
  QMP screen capture.
- Added `tests/Framebuffer.ps1`: normal framebuffer and missing-framebuffer checks.
- Added this report. Rebuilt `build/seyrix.iso` with the existing Clang/LLD pipeline.

## Obtaining and mapping the framebuffer

The revision-0 framebuffer request is retained in `.limine_requests`. Before the
CR3 switch, the driver validates the response, pointer array and descriptor prefix
against reserved bootloader memory. It selects the first supported framebuffer
and copies only the required scalar fields. It retains no loader framebuffer
pointer for drawing. Response revisions 0 and 1 are accepted.

With Limine base revision 3, the framebuffer address is in the HHDM. Subtracting
the validated HHDM offset obtains the physical start. Both `pitch * height` and
the rounded 4 KiB page range must lie wholly in a `MEMORY_FRAMEBUFFER` region.
The existing VMM excludes those regions from its normal direct map. After
`vmm_init()` activates Seyrix's CR3, the driver explicitly maps each required
physical page at `hhdm + physical`. These mappings are supervisor-only,
writable and non-executable. PCD/PWT select PAT entry 3; the helper checks PAT
support and verifies that entry is UC before using it. No WB framebuffer alias
is created. These kernel mappings are inherited by process address spaces
through the existing supervisor kernel subtree sharing.

## Rendering and limitations

Original built-in 5x7 bitmaps cover only the characters in this fixed message.
The title is scaled 4x and the two body lines 2x, white on black. Each pixel uses
`y * pitch + x * bytes_per_pixel`; padding bytes are untouched. Byte writes avoid
alignment requirements and support 24-bit and 32-bit RGB with three disjoint
8-bit masks at validated shifts. There is no library, allocation of pixel buffers,
terminal, GUI or runtime dependency.

Supported modes have width 512–16384, height 160–16384, and at most 64 MiB of
framebuffer bytes. Smaller modes, indexed color, other bit depths/mask sizes,
overlapping masks, malformed bounds and unsupported metadata are rejected.
This is a single boot image on one selected monitor, with no scrolling or updates.

Missing or invalid responses and mapping failure log an additional framebuffer
status line and return. Boot continues through the existing serial path without
a framebuffer panic. Mapping failure removes any framebuffer leaves installed
by that attempt; VMM retains its allocated page tables under its existing policy.

## Verification

`tests/Framebuffer.ps1` boots QEMU with its default VGA and with `-vga none`.
Both runs use the normal full Phase 0–4 smoke checks, including the owned CR3,
permissions, scheduler and Ring 3 isolation markers. The VGA run additionally
requires the successful drawing marker and captures
`build/verification/framebuffer.ppm` via QMP; the no-VGA run requires the missing
framebuffer fallback marker. Serial evidence is saved alongside the screenshot.

The full `tests/Phase4.ps1 -SkipClean` suite also exercises the earlier phase
fault, panic, memory, timer, negative-control and multi-RAM tests and restores
the normal ISO. Phase 5 was not started; scheduler, process, interrupt and Ring 3
code are unchanged.

Results on 2026-10-05: both framebuffer tests passed. The captured QEMU screen
was visually inspected and contains the exact three requested lines. The full
Phase 0–4 suite passed, including 64/128/256 MiB boots, with the normal ISO
restored. The final normal boot reports framebuffer drawing under owned paging.
The suite log is `build/phase4-framebuffer-suite.log`; detailed phase transcripts
and individual serial/register/PIC evidence are in `build/verification/`.
The PPM screenshot was also converted to `build/verification/framebuffer.bmp`
for convenient viewing. Physical hardware boot is still untested.
