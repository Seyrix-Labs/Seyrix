# Phase 8B.5 Inventory-Only UEFI USB Image Report

Date: 2026-10-19

Status: **Image preparation and software verification complete. Physical test not run.**

## Baseline and scope

The initial workspace checkout was clean on branch `work` at `b70e742409a0068d666ede924741747c298a34cd`. The pushed `phase8b5-physical-usb-preflight` branch was fetched, verified at `49f02d2f2728fbd3695caff32562c2ed773fd92c`, and checked out before implementation. The Phase 8B.5 investigation and acceptance reports, USB enumeration rejection diagnostics, BOT/SCSI discovery diagnostics, VPD status reporting, and the 13-case inventory test were present before work began.

The image builder and raw-image UEFI QEMU check were added in commit `a3985da394790daed0088cb43d04585dc16fffd3`. No kernel source or write-authorization code was changed for this image preparation. Phase 8C was not started.

## Image profile and validation

The image was built with `scripts/Build.ps1 -UsbStoragePhysicalPreflight -BootCheckpoint 0`, without any USB/SCSI identity-pin arguments. `scripts/New-UsbStoragePhysicalPreflightImage.ps1` packages the dedicated build using the existing `SeyrixUsbImage.CreateInventoryOnlyPreflight` and `ValidateInventoryOnlyPreflight` implementation in `scripts/UsbImage.cs`.

The generated raw image is 128 MiB and has a protective MBR, matching primary and backup GPT metadata with valid CRCs, one bounded EFI System Partition, and a validated FAT32 layout. The on-image file reader confirmed the exact bytes of `EFI/BOOT/BOOTX64.EFI`, `boot/seyrix-kernel.elf`, `limine.conf`, and the inert 64-byte zero initramfs against their build inputs. In particular, the embedded kernel is byte-for-byte identical to the audited `seyrix-kernel.elf`.

The build marker records an empty identity pin, `physical_write_authorization=false`, and `false` for writer, block registry, filesystem, and partition publisher inclusion. The linked-symbol audit passed for all 40 prohibited writer, flush, storage initialization, partition publication, mount, and authorization symbols; the map also excludes their prohibited source files. Its audited map SHA-256 is recorded below.

## Regression results

| Check | Result | Evidence |
|---|---|---|
| USB preflight and related host regressions | PASS | `tests/UsbStoragePhysicalPreflightHost.ps1`; covers identity/geometry/partition fail-closed behavior, USB topology, BOT/SCSI command restrictions, xHCI storage lifecycle, and HID mouse regressions. |
| QEMU inventory matrix | PASS, 13/13 boots | `tests/UsbStoragePhysicalPreflightQemu.ps1`; every disposable backing image retained its whole-image SHA-256 and QMP recorded zero writes, write bytes, and flushes. |
| UASP-only interface case | PASS | Interface `08/06/62` was identified and rejected before BOT/SCSI discovery; QMP recorded zero reads, writes, and flushes. |
| Raw-image UEFI boot | PASS | `tests/UsbStoragePhysicalPreflightRawUefiQemu.ps1`; OVMF booted the raw image as USB storage, the kernel inventoried one device with `NO_IDENTITY_PIN`, and QMP recorded zero backing-device writes, write bytes, and flushes. The image SHA-256 was unchanged before and after. |
| GPT/FAT32 and embedded file validation | PASS | Existing inventory-only USB image builder validation, run after writing and reopening the actual raw image. |
| Linked-symbol audit | PASS | `physical-preflight-build.json`; link-map SHA-256 matches the audited map. |

The 13 inventory scenarios were 512-byte MBR, 4096-byte GPT, invalid GPT metadata, overlapping MBR, capacity mismatch, duplicate bridge serial, three-device inventory, two enumeration orders, removal before selection, configured read-error backend, missing USB serial/unusable VPD 0x83, and UASP-only storage. All cases remained inventory-only; target-specific partition and media-read checks stayed `NOT_TESTED`. The configured read-error backend was not triggered because the unpinned profile correctly stopped before target-specific reads.

## Artifacts and hashes

Artifacts are in the ignored `build/` tree and are available in this workspace. The manifest and result files contain the same run details.

| Artifact | Size | SHA-256 |
|---|---:|---|
| Raw UEFI USB image: `build/usb-storage-physical-preflight/seyrix-usb-physical-preflight-uefi.img` | 134,217,728 bytes | `a6df426fb3baea81d6385cdf10c12f6c2a896b5e87e13b605a9e32948c094839` |
| Preflight ISO: `build/usb-storage-physical-preflight/seyrix-usb-physical-preflight.iso` | 4,700,160 bytes | `818cc40e91720f4066cdc93b20ab2541aed08623160340d339e856a397b6ce45` |
| Kernel ELF: `build/usb-storage-physical-preflight/seyrix-kernel.elf` | 744,640 bytes | `c65a27563d77be4936ffa496a155e8fcead97343cacf39188f782065a9d0ba27` |
| Audited link map: `build/usb-storage-physical-preflight/kernel.map` | 207,490 bytes | `9c8e7de9b51d21ceba38153958503e88a9274fa87bb104f235f8d2526d6101ef` |
| Inert initramfs: `build/usb-storage-physical-preflight/initramfs.sxr` | 64 bytes | `f5a5fd42d16a20302798ef6ed309979b43003d2320d9f0e8ea9831a92759fb4b` |
| Image manifest: `build/usb-storage-physical-preflight/usb-image-manifest.json` | — | `592d0e5dcd0afdfc1eb9acd66be54d726ecd158ca8d0bc37904a38747f5bee3e` |
| QEMU matrix results: `build/verification/usb-storage-physical-preflight-qemu/results.json` | 9,092 bytes | `06a7830609274c16ac3b2d9a78a02a4e09f57c0c76b13c68eee4df9417258e3f` |
| Latest raw UEFI QEMU result: `build/verification/usb-storage-physical-preflight-raw-uefi/b0c4c59834bc4f38998eba32a2f12ddf/result.json` | — | `eceec4e5682cd30c20293f5ce3c9513b4ab7e54b87e491d1112d30e40def6cc3` |

The ISO is generated by the QEMU matrix and packaging scripts; the raw UEFI image is the deliverable intended for the separate computer-side physical test. The build manifest records the source commit used to create these artifacts as `a3985da394790daed0088cb43d04585dc16fffd3`.

## Cloud limitations and physical follow-up

Codex Cloud provided the pinned PowerShell, Clang/LLD, xorriso, QEMU, and OVMF toolchain through `/workspace/setup/activate.sh`. It did not provide the user's physical USB adapter, Hitachi disk, or physical USB passthrough. No raw host disk was opened, no USB media was flashed, and no physical write or flush was attempted.

QEMU establishes that this image boots in the tested OVMF/xHCI configuration and that the emulated backing file receives no writes or flushes. It cannot establish physical adapter compatibility, whether the adapter uses BOT or UASP, or the identity of a connected physical drive. The physical device still has no independently reviewed USB VID/PID, SCSI INQUIRY fingerprint, and VPD 0x83 LU identifier recorded here. For that reason, the image has no identity pin, target-specific geometry/partition/media reads remain `NOT_TESTED`, and the eventual computer-side run must use the separate inventory-only procedure in [the Phase 8B.5 preflight procedure](phase8b5-physical-usb-preflight-procedure.md).
