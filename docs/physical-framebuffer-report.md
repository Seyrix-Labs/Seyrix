# Physical framebuffer investigation (Phase 0–4 only)

## Evidence and diagnosis

The physical symptom is an unresolved black screen. No physical serial trace or
checkpoint observation is available yet. QEMU success does not establish a fix
on either the modern PC or the Lenovo.

The audit found a concrete early-stop mechanism: `seyrix_entry` required COM1
loopback success, then `kernel_main` and `log_text` required every serial write
to succeed. A PC without the legacy UART could halt before any framebuffer write.
The old implementation first drew only after GDT/TSS/IDT, memory-map validation,
PMM and replacement CR3. Thus none of these failures was visually distinguishable.
UART output is now best-effort; absent or timed-out COM1 does not stop boot.
Available COM1 still receives the existing diagnostics, plus the framebuffer logs.

Other plausible weaknesses were silent descriptor rejection (24/32 bpp and
8-bit channels only), a requirement that firmware PAT slot 3 be UC, and a gap
between the CR3 switch and later framebuffer mapping. The arithmetic already
used `pitch * height`, 64-bit physical/HHDM addresses, page-aligned ranges and
writable/NX device pages. It did not use identity mapping or truncate to 32 bits.
There is no evidence that those original paging calculations caused the physical
failure. A firmware failure before kernel entry remains another possibility.

## Original ownership and paging audit

The revision-0 request is in `kernel/arch/x86_64/boot.c` in `.limine_requests`.
Originally its response was accessed at the end of `boot_memory_init`, after
validated memory/HHDM responses. Pointer storage had to be HHDM-addressed and
inside a BOOTLOADER_RECLAIMABLE (kept reserved) region. Descriptor fields were
copied into static kernel storage; EDID/mode-list pointers were not used later.
The old code accepted RGB memory model, 24/32 bpp, three disjoint 8-bit masks,
512–16384 width, 160–16384 height, padded pitch, and at most 64 MiB.

The Limine virtual address was converted to physical by subtracting the HHDM
offset. The complete pixel range and its page-rounded range had to fit a
FRAMEBUFFER region. Those regions were deliberately excluded from the ordinary
RAM direct map. The old late renderer added UC, supervisor, writable/NX 4 KiB
mappings at HHDM + physical after replacement CR3. Addresses above 4 GiB were
already representable and independent of installed RAM size. W^X/NX/WP did not
prevent writable framebuffer access. Reserved loader memory remained mapped,
so metadata survived CR3, although the renderer used only its own copies.
The old round-up lacked an explicit local overflow guard, depending instead on
validated boot-map coverage and HHDM bounds. The new helper guards it directly.

## Validation and pixel format

The entry path logs response presence, count and candidate index. It checks the
inherited HHDM page-table translations for the response, pointer array, each
revision-0 descriptor prefix, and every page of the selected pixel range before
dereferencing/writing that range. A small inherited memory-map check also proves the entire aligned aperture is FRAMEBUFFER memory and rejects contradictory non-framebuffer overlap before the first store. These walks support inherited 4 KiB, 2 MiB and
1 GiB leaves and require pixel pages to be writable and translate to the expected
physical addresses. Limine's valid four-level tables and their HHDM mappings are
protocol prerequisites; arbitrary corrupted page-table memory cannot be recovered
safely before an IDT exists. Other entry responses retain the existing protocol
trust model. The base-revision check still precedes framebuffer access.

The pure helper rejects null descriptions/output, noncanonical or unaligned HHDM
offsets, non-RGB memory models, bpp outside {16,24,32}, dimensions outside
1–16384, pitch smaller than width * bytes_per_pixel, multiplication overflow,
zero or >=32-bit channel sizes, shifts outside bpp, masks extending beyond bpp,
and overlapping masks. It rejects pixel spans above 64 MiB, addresses below the
HHDM, physical/span/round-up overflow, physical end beyond the 52-bit page-table
address representation, and HHDM addition overflow. This is a deliberate bounded
boot renderer; unsupported layouts retain serial output without pixel writes.
Tiny valid surfaces clip the message; the four requested lines need 424x150 pixels
at the chosen font sizes. Normal physical modes exceed this.

Response revisions 0/1 and counts 1–64 are supported. Before PMM, ownership checks
require response, list and descriptor prefixes in reserved loader RAM, and both
the byte span and entire page-rounded span in one FRAMEBUFFER memory region.
Conservative rejection of fragmented/incorrect memory-map ownership is logged.
No speculative MMIO mapping or general memory-permission relaxation is performed.

Packing scales each 8-bit input channel to the supplied mask's full range with
rounding, using 64-bit multiplication (including RGB565 and RGB10). Mask shifts
then combine the channels; unused bits are zero. Byte stores produce x86
little-endian 16/24/32-bit pixels. Each row uses pitch and each pixel checks x/y
bounds. Pitch padding is not painted. RGB and BGR and nonstandard valid shifts
use exactly the same code.

## Mapping strategy

`size = pitch * height`; `physical = Limine_address - hhdm`;
`start = physical & ~4095`; `end = (physical + size + 4095) & ~4095` (exclusive).
All additions and multiplications are checked before rounding. Every page in
[start,end) is mapped at hhdm + page while constructing the owned root, before
CR3 is installed. The original offset within the first page is preserved.
Mappings are supervisor-only, writable and NX, using an existing verified UC
PAT entry selected from all eight slots. PAT itself is not changed. If there
is no UC slot, no PAT support, an allocation failure or an address conflict,
new framebuffer leaves are rolled back and the serial boot path continues.
The VMM retains empty table frames under its existing ownership policy.
Ordinary RAM maps still exclude framebuffer memory: there is no owned WB alias.
The inherited cache attributes are used for the early writes; sfence follows
each checkpoint. No cache mode is imposed on firmware mappings.

The upper-half framebuffer mappings are established before process roots are
created and inherited through the existing shared supervisor page tables.
No response/descriptor/EDID/mode pointers are needed for subsequent rendering.

## What to observe on the next physical boot

Checkpoint bands occupy five horizontal strips; they remain on the right side
when the final black text panel appears. They deliberately have no delay: even
rapid checkpoints remain visible together. Use the highest completed strip,
not simply the presence of a lower strip, to judge progress. A partially drawn
strip can mean a fault occurred during the write; serial checkpoint labels are
attempt markers, not proof that a monitor presented every store.

| Highest visible result | Meaning |
|---|---|
| Black, no colored strip | Kernel may never have entered; missing/unsupported framebuffer, bad handoff, or extremely early failure also remain possible. This does not establish a GPU-driver problem. |
| A: top strip dark red (128,0,0) | Entry reached, a framebuffer response/candidate passed safe arithmetic and inherited translation checks, pixel stores began. |
| B: second strip ochre/yellow (180,120,0) | Boot memory-map and framebuffer metadata/range ownership validation completed. |
| C: third strip dark blue (0,0,160) | PMM and owned page-table construction progressed to a final write using Limine paging, before owned framebuffer mappings/CR3 installation. |
| D: fourth strip dark green (0,128,0) | Owned CR3 installed and framebuffer stores began through the new mappings. Later initialization may still fail. |
| E: bottom strip gray (64,64,64), final SEYRIX panel | Normal Phase 0–4 tests completed, including scheduler/Ring 3/isolation. The kernel reached the normal completion point. |

The final panel contains `SEYRIX`, `Seyrix kernel successfully started.`,
`Physical hardware boot test.`, and `Phase 4 complete.` E occurs after
`process_self_test`, not merely after enabling paging. Fault-test images can
intentionally stop before E. No keyboard/mouse interaction is expected.

If available, capture COM1 at 115200 8N1. Logs include presence/count/index,
Limine virtual and derived physical addresses, width/height/pitch/bpp/model,
all three mask sizes/shifts, calculated byte size, aligned physical start/end,
page count, explicit rejection reasons and `FB CHECKPOINT A` through `E`.
Invalid descriptors whose arithmetic cannot be trusted have no invented size
or mapping range printed. Metadata logs precede the first pixel stores.

Write only the rebuilt `build/seyrix-usb.img` to the intended removable device
using your existing physical-test procedure. This task does not write any device.
Record firmware settings (UEFI/Secure Boot), monitor/cable/output, GPU and the
highest visible strip or a photo. Lenovo's Windows fallback could be firmware
rejecting the USB/loader before entry; these kernel checks cannot diagnose a
loader which is never invoked. Black after selecting the modern PC's USB does
not by itself prove control reached Seyrix. No native GPU, GOP or input drivers
were added. Phase 5 has NOT started.

## Reproduction and executed results

Run `tests/FramebufferLayout.ps1` (set SEYRIX_PYTHON if needed),
`tests/Phase4.ps1 -SkipClean`, `tests/Framebuffer.ps1`,
`scripts/New-UsbImage.ps1`, then `tests/UsbBoot.ps1` and `tests/NoSerialFramebuffer.ps1`.
`tests/Smoke.ps1 -Framebuffer Displayed` requires all five serial markers in
order. The existing no-VGA path verifies serial-only Phase 0–4 completion.
Host tests load a freestanding DLL built from the actual kernel layout/packing
header, with no copied Python implementation of the validator. They test padded
pitch at 800x600/1024x768/1920x1080/2560x1440/3840x2160, unaligned addresses above
4 GiB, 4 GiB/16 GiB/8 GiB boundary crossings, RGB/BGR/unusual shifts, RGB565/RGB10,
null descriptors, invalid dimensions/pitch/model/bpp/masks, size and address
overflows. Failed validation must leave the output structure unchanged.

The complete changed-file inventory and executed verification results follow.

## Changed files

- `kernel/arch/x86_64/boot.c`: best-effort UART initialization and entry framebuffer capture.
- `kernel/arch/x86_64/paging.c`: inherited translation checks, UC PAT slot selection, framebuffer mapping before CR3 and checkpoint D after CR3.
- `kernel/arch/x86_64/serial.c`: stop retrying a UART after its first transmission timeout.
- `kernel/core/log.c`: serial logging cannot panic the kernel merely because COM1 is unavailable.
- `kernel/core/main.c`: preserve initial serial text; render checkpoint E/final panel after actual Phase 4 completion.
- `kernel/drivers/framebuffer.c`: metadata logs, validated capture, checked mappings, rollback, bands, format-aware pixels and final text (including the required m, p and 4 glyphs).
- `kernel/include/seyrix/fb_layout.h`: shared pure arithmetic and packing helpers.
- `kernel/include/seyrix/framebuffer.h`: early/capture/map/owned/final renderer interfaces.
- `kernel/include/seyrix/vmm.h`: inherited HHDM range-check interface.
- `tests/Smoke.ps1`: ordered checkpoint requirement for displayed-framebuffer boots.
- `tests/FramebufferLayout.ps1`: compile/link/run host helper tests; SEYRIX_PYTHON override supported.
- `tests/fb_layout_host.c`: minimal DLL exports of actual kernel helpers.
- `tests/framebuffer_layout.py`: 66 synthetic C-helper cases, null-output and packing assertions, and final-banner glyph coverage.
- `tests/NoSerialFramebuffer.ps1`: launch the missing-COM1 verification.
- `tests/no_serial_framebuffer.py`: remove the QEMU UART, capture via QMP, require exact final screenshot equality with the serial boot.
- `docs/physical-framebuffer-report.md`: complete audit, rules, interpretation, reproduction and evidence.

Generated ELF/ISO/raw USB images, logs, DLL and screenshots are under ignored
`build/`; downloaded tools and pinned Limine were not changed.

## Executed verification — 2026-10-05

| Check | Result / evidence |
|---|---|
| Actual C helper host tests | PASS: 66 synthetic descriptor/range cases, additional null-output/packing assertions, and complete banner glyph coverage. |
| Complete existing Phase 0–4 suite | PASS: `tests/Phase4.ps1 -SkipClean`; normal boots at 64/128/256 MiB, divide/UD/page/guard/double faults, WP/NX, missing/malformed required responses, PMM exhaustion/recovery, panic, missing compiler and mismatched-smoke negative controls, extended timer and unrouted IRQ; scheduler/Ring 3/isolation/stress checked by existing smoke assertions. See `build/verification/phase1-suite.log`, `phase2-suite.log`, and per-mode serial/register logs. |
| Final normal BIOS/CD boot | PASS: fresh build and ELF inspection via `tests/Framebuffer.ps1`; checkpoints A→B→C→D→E required in order, full normal Phase 0–4 smoke checks. |
| No framebuffer | PASS: QEMU `-vga none`, absent framebuffer response logged, serial fallback reaches Phase 4 and kernel idle. `build/verification/no-framebuffer-serial.log`. |
| EDK2/raw removable USB | PASS: `tests/UsbBoot.ps1`, fresh variables copied from EDK2 template, pflash EDK2 code, raw USB-storage device, no CD-ROM and no SeaBIOS fallback. Both valid raw image inspection and corruption negative controls passed. `build/verification/usb-uefi-command.txt` records the command. |
| Screenshots | PASS: visually inspected both BIOS and EDK2 final screenshots; all four requested lines are legible. All five checkpoint-band RGB values checked exactly. BIOS and EDK2 pixel images are identical. `build/verification/framebuffer.png` and `usb-uefi-framebuffer.png` (original QMP PPMs retained). |
| COM1 absent | PASS: `tests/NoSerialFramebuffer.ps1`, QEMU `-serial none`; final screenshot is byte-identical to the verified BIOS serial boot. Reaching E means the normal Phase 4 tests returned successfully without a UART. `build/verification/no-serial-framebuffer.ppm` and `.command.json` / `.qemu.log`. |
| Source hygiene | PASS: `git diff --check`; C17 freestanding build with existing warning-as-error flags and ELF permission checks. |
| Physical modern PC | UNVERIFIED: no new physical boot performed in this session. COM1 dependency is a proven code-path weakness, not a confirmed diagnosis of this PC. |
| Physical Lenovo | UNVERIFIED: boot-path fallback still requires firmware/media observations. |

Both QEMU framebuffers were 1280x800, 32 bpp, RGB model, 8-bit masks at
R16/G8/B0, pitch 5120, size 4,096,000 bytes and 1000 mapped pages.
BIOS physical range was [0xfd000000,0xfd3e8000); EDK2 was
[0x80000000,0x803e8000). Thus above-4-GiB, padded-pitch and alternate-format
coverage is synthetic host coverage, not a claim that QEMU exercised every
physical layout. The complete metadata and checkpoint traces are in
`build/verification/framebuffer-serial.log` and `usb-uefi-serial.log`.

The final normal `build/seyrix-kernel.elf`, `build/seyrix.iso` and
`build/seyrix-usb.img` were rebuilt; the USB image contains the exact inspected
current kernel and existing pinned EFI loader/configuration. No physical disk
was written. A fresh physical boot should be judged by the highest visible
checkpoint and final banner using the interpretation table above.

Phase 5 was NOT started. No USB, input, GPU, GOP, storage, filesystem, shell,
network, ACPI expansion or SMP drivers/functionality were added.

## Physical tester follow-up — 2026-10-05

After the implementation and QEMU verification above, the physical tester
reported: "issue is fixed." This is user-reported physical confirmation;
Codex did not independently observe the machine or capture a physical serial
trace. The earlier UNVERIFIED entries describe the implementation-session
status before this follow-up. No separate Lenovo retest result was supplied.
