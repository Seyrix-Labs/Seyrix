# Seyrix — Phase 9F.4 Physical USB Image and Regression Verification

**Date:** 2026-10-22
**Status:** Raw UEFI USB image verified in QEMU. Manual physical testing is still required; tearing is not declared fixed.

## 1. Summary

Rebuilt `build/seyrix-dev.img` from the current Phase 9F.4 kernel and Aero outputs using the repository's existing build and image scripts. The resulting 128 MiB raw image passes GPT/FAT32 validation, contains the current kernel and initramfs byte-for-byte, and boots through Limine in EDK2 UEFI QEMU. Shell input, Aero rendering, menu controls, window dragging, resizing, application exit, and shell recovery passed against this raw image.

The image present at the start of this work had SHA-256 `158282bbe048258569394c86b12a04baf1ce275d3a6a7284862020bb1427543a`. Its sidecar recorded a timestamp and image hash but no source revision. Validation against the current build rejected its embedded `/boot/seyrix-kernel.elf`; its exact source provenance cannot be recovered from that sidecar. The stable filename alone did not establish that it contained Phase 9F.4.

No physical storage device was opened or modified. QEMU attached the generated image as a raw USB mass-storage device with `snapshot=on`; no ISO or physical disk was attached. The earlier physical observation of smooth response with visible horizontal tearing remains the baseline to compare manually.

## 2. Image-generation pipeline and provenance

The existing scripts were reused without changing the image pipeline:

1. `scripts/Build-Phase9A.ps1 -LogLevel Info` rebuilt the kernel, shell, Aero compositor, demo clients, fonts, and Phase 9A initramfs, then produced the canonical ISO and its build identity.
2. `scripts/New-UsbImage.ps1 -OutputName seyrix-dev.img` consumed `tools/limine/BOOTX64.EFI`, `build/seyrix-kernel.elf`, `tools/limine.conf`, and `build/initramfs.sxr`. It wrote and validated a temporary image before transactionally replacing the canonical development image and sidecar manifest.

`scripts/Build-Seyrix.ps1` is the general build entry point and calls `Build.ps1`, `New-Image.ps1`, and `New-UsbImage.ps1`. For the Aero development image, the verified sequence above is required because `Build-Phase9A.ps1` adds the Aero applications to the initramfs.

The GPT/FAT32 writer in `scripts/UsbImage.cs` uses fixed disk and partition identifiers, fixed FAT directory timestamps, a fixed volume serial, and exact input bytes. Its image-format stage is deterministic for identical inputs by inspection. The JSON sidecar's `updated_utc` is intentionally time-varying. The raw-image sidecar contains the image hash and layout, not source provenance; the associated source/build identity below is from `build/seyrix.iso.build.json`, and the raw image was independently checked against the same build artifacts.

The build manifest identifies source revision `e94adfc0f6ec70b8f791d89caa80026d8776dea1`, profile `Phase9A` / `Info`, and Limine commit `7a9013f305de0bea1f6310e76e7baba30499fef0`. Its source fingerprint covers `kernel`, `userland`, `scripts`, and `tools/limine.conf`; a pre-existing working-tree edit in `scripts/Common.ps1` was included in that fingerprint. No kernel or userland source file was dirty at image build time. The later test-fixture-only change described in section 6 is outside the fingerprint scope and does not affect the image.

The kernel's Limine internal-module request loads `/boot/initramfs.sxr`; the Limine configuration selects `boot():/boot/seyrix-kernel.elf`. The existing removable-media path `/EFI/BOOT/BOOTX64.EFI` and Limine boot mechanism were preserved.

## 3. Image contents and partition verification

`tests/Inspect-UsbImage.ps1 -ImagePath build/seyrix-dev.img -NegativeControls` passed after the rebuild and again after QEMU testing. It checked both GPT headers and arrays, CRCs, the protective MBR, FAT32 geometry, backup boot sector and FSInfo, FAT mirrors, allocation chains, required file paths, and exact boot-file contents. Its in-memory corruption controls rejected modified GPT, FAT, directory-entry, and EFI-file data.

The image layout is:

| Item | Value |
| --- | --- |
| Image size | 134,217,728 bytes (128 MiB) |
| Logical sectors | 262,144 × 512 bytes |
| Protective MBR | LBA 0 |
| Primary GPT | Header LBA 1; 128 entries beginning at LBA 2 |
| EFI System Partition | One FAT32 partition, LBA 2048–262110 inclusive |
| Backup GPT | Entry array begins at LBA 262111; header at LBA 262143 |
| FAT32 | 32 reserved sectors, two 2048-sector FATs, 512-byte clusters |

The FAT32 volume contains `/EFI/BOOT/BOOTX64.EFI`, `/limine.conf`, `/boot/seyrix-kernel.elf`, and `/boot/initramfs.sxr`. The validator confirmed the UEFI loader is an AMD64 PE32+ EFI application and the kernel is an x86-64 ELF64 executable. The generated initramfs is SXR1 with 22 entries and 511,348 bytes. It contains `/bin/sh`, `/bin/aerocomp`, `/bin/aero-one`, `/bin/aero-two`, `/bin/aero-ui-demo`, the C++ demo, and the other configured shell applications.

Inter Regular, Inter Semibold, and Noto Sans fallback fonts are part of the generated Aero font atlas linked into the UI application; they are not separate FAT files. The Aero binaries in the initramfs match their freshly built artifacts. For example, `/bin/aerocomp` has SHA-256 `9c3fc35eb04ecb1269cfa530509dacc37bde6c9b36018540f108767266ccad8e`, and `/bin/aero-ui-demo` has SHA-256 `ffb77b64e6ce2e3eafa8f1133bf039f33818dfef0cd5ca1b3d68e2f1616aa14c`.

## 4. Build identity and hashes

| Artifact or identity | Value |
| --- | --- |
| Raw image | `build/seyrix-dev.img` |
| Image SHA-256 | `bd3626280e10302e7dba3d82dd5888856bfb71e2c538d13b7db52bb507706fd0` |
| Kernel SHA-256 | `2c36bb1407a96899f8ade450d18363238cc494558cfb1a1eec352238163e321a` |
| Initramfs SHA-256 | `2cf6ae9c4ae1a8cc2f75d5dc5c0990af4e95f31c85faa76c8a58e68a59acb95c` |
| Aero compositor SHA-256 | `9c3fc35eb04ecb1269cfa530509dacc37bde6c9b36018540f108767266ccad8e` |
| `aero-one` SHA-256 | `f9b50e737b7559c2dc202f0b554564efd94794002fd60458d57aa38c71f4e34b` |
| `aero-two` SHA-256 | `38b0142f185fe964fa84da1d6f41a2e9aa91de689c1ed2b1eba517d4300b496a` |
| Aero UI demo SHA-256 | `ffb77b64e6ce2e3eafa8f1133bf039f33818dfef0cd5ca1b3d68e2f1616aa14c` |
| ISO SHA-256 | `98b4a4242573ee71a4affadcae4702b876e62a4032d85bcc029d75351f8c275e` |
| Source Git commit | `e94adfc0f6ec70b8f791d89caa80026d8776dea1` |
| Source fingerprint | `5540beeac7fcdbea15b9b6b9b2052cd990bb0ed29977458cb98ff002e711fe5e` |
| Build ID | `0edf0a2d7a6c5e2c7cd458de6ac696c83abc72ded3d2ee2e7d2bf376e3085cfa` |

The image SHA-256 matched its sidecar both before and after the QEMU suites. The sidecar's `persistent_data` field is false.

## 5. UEFI QEMU results

The basic raw-image boot check passed with `tests/UsbBoot.ps1 -Image build/seyrix-dev.img -Production`. It used QEMU 11.0.50, EDK2 x86-64 firmware, fresh copied NVRAM variables, and the raw GPT/FAT32 image as a USB mass-storage device. Limine loaded the kernel, the kernel initialized USB and recognized the image's GPT/ESP, and the shell prompt became responsive. The saved command is `build/verification/usb-uefi-command.txt`; serial output is `build/verification/usb-uefi-serial.log`.

An initial invocation used `-Regression`, whose smoke expectation is the kernel idle-loop marker. The development image correctly continued into userspace, so that invocation timed out at the shell prompt. Rerunning with the matching `-Production` expectation passed the complete production Phase 0–4 serial/register checks. This was an expectation mismatch in the test invocation, not a boot failure.

The existing desktop suites were then run against the same raw image by a temporary runner under `build/verification/phase9f4-usb/`. The runner replaced the ISO argument with a raw USB device and enabled QEMU snapshot mode; the recorded QEMU arguments contain no `-cdrom` and set `physicalDisksAttached` to false.

| Suite | Result |
| --- | --- |
| `phase9c_qemu.py` | PASS on UEFI raw USB, 128 MiB, 1280×800; 34 screenshots. Verified both appearances, graphical app launches, dock/menu, window controls, crash isolation, cleanup, and shell recovery (`Phase5C interactive session recovered`). Evidence: `build/verification/phase9f4-usb-phase9c/uefi-128-shell-result.json`. |
| `phase9f_launch.py` | PASS on UEFI raw USB. Shell keyboard input worked; mouse input overlapped Aero's initial presentation; the first visible frame matched the stable complete frame. Diagonal, horizontal, and vertical resize commits passed at 592×320, 624×320, and 624×344. Keyboard text changed during resize. Evidence: `build/verification/phase9f4-usb/launch-tcg-timing.json`. |
| `phase9f4_drag_qemu.py` | PASS on UEFI raw USB. A 200×160 window drag ended at (600, 360); static content matched 100%, and the old location had zero differing pixels. Aero closed with graphics, IPC, render-memory, and compositor cleanup passing. Evidence: `build/verification/phase9f4-usb/drag-tcg-result.json`. |

The drag run recorded 59 drag-damage presentations, 147 total damage batches, a maximum of two tiles per batch, and zero queue drops. QEMU's guest timing resolution was about 10 ms and TSC frequency was zero, so timing quantiles were unresolved. These are software composition and copy-path checks; they say nothing about panel scanout or physical tearing.

## 6. Phase 9E Windows host-fixture failure

The reported exit `-1073741819` (`0xC0000005`) reproduced from a clean `aero_host.dll` when the fixture was invoked using Python 3.15. The same clean fixture passed with Python 3.12. Calling the failing C function through a C# P/Invoke harness passed 50 repetitions. Compiler assembly showed that `aero_host_resize_frame_transaction_run` allocated a 41,896-byte stack frame in one step, while `tests/Phase9AHost.ps1` compiles the Windows host DLL with `-mno-stack-arg-probe`. This made the test's large automatic staging buffer sensitive to the Python 3.15 ctypes call stack; the evidence points to a Windows host-fixture stack-probing issue, not a production Aero memory-safety regression.

`tests/aero_host.c` now keeps the same 40 KiB staging buffer in static test storage. No assertions, pixel checks, or transaction coverage were removed or relaxed. A clean fixture rebuild passed under both Python 3.12 and Python 3.15, and the complete `tests/Phase9E.ps1 -HostOnly` wrapper passed under Python 3.15. The installed LLVM package did not include a Windows AddressSanitizer runtime; the diagnosis used generated assembly and differential native-call tests instead.

## 7. Remaining limitations and manual physical test

QEMU cannot verify the physical display's scanout timing or prove that horizontal tearing has changed. Phase 9F.4 still has no synchronized framebuffer page flipping or vblank wait. This work introduced no frame-rate limit, rendering delay, full-screen redraw, hot-path serial logging, GPU path, or scheduler/USB/graphics architecture change. No Phase 9F.5 work was started.

To test the image manually:

1. Use a raw-image/DD writer with `build/seyrix-dev.img` (SHA-256 above); do not select ISO mode. Verify the target USB by model and capacity before writing. This task did not perform that write.
2. Boot the USB through UEFI and confirm the shell and Aero desktop at the same display mode used for the prior physical test.
3. Try pointer movement, dock/menu buttons, window dragging in horizontal and diagonal sweeps, and horizontal/vertical/diagonal resizing. Close Aero and check shell recovery.
4. Compare smoothness and tearing against the pre-9F.4 physical baseline on the same monitor, resolution, and refresh rate. Record whether a horizontal discontinuity remains. Do not mark tearing fixed until this physical comparison is complete.

## 8. Repository changes

Task changes are limited to `tests/aero_host.c` and this report. Generated images, QEMU snapshots, logs, screenshots, and the temporary raw-USB test runner remain under `build/` and are not committed.
