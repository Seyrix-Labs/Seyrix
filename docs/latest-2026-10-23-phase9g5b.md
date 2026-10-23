# Seyrix Phase 9G.5B — Read-Only Framebuffer Ownership Provenance

**Date:** 2026-10-23
**Status:** Diagnostic implementation and verifier complete; strict ownership proof rejected because the boot path negotiated VirtIO-GPU features.
**Recommendation:** **NO-GO for Phase 9G.5C.** Keep the Phase 9G.5 safety gate closed.
**Scope:** Controlled QEMU TCG only. No physical GPU/disk, passthrough, DMA, reset, Aero migration, or Phase 9G.5C work.

## Decision

The guest's Limine framebuffer interval matched the dedicated QEMU Standard VGA BAR0 exactly and fit within its 16 MiB extent. The guest also reported the same PCI identities and assigned BAR bases as QMP, with zero PCI configuration write attempts and zero active BAR sizing attempts.

The run is still **rejected**. QEMU's trace recorded `virtio_gpu_features virgl 0`, including when the VirtIO-GPU legacy interface was disabled. QEMU wires this event to the VirtIO-GPU `set_features` callback, so a device feature negotiation occurred somewhere in the firmware/bootloader path. The run therefore does not satisfy the strict “no VirtIO-GPU initialization” condition. The trace does not identify whether SeaBIOS or Limine initiated it; the diagnostic kernel does not link a VirtIO-GPU driver.

UEFI is **blocked**. The installed OVMF firmware volume is opaque and this run has no safe way to exclude VirtIO-GPU binding or capture a trustworthy GOP-to-PCI association before handoff. No UEFI boot was attempted. The x86-64 EDK2 OVMF build manifest includes `VirtioGpuDxe`; this is a reason not to assume that the bundled OVMF profile leaves the VirtIO-GPU untouched, not proof of the exact contents of this binary.

## Implemented

- Added an exclusive `FramebufferOwnershipDiagnostic` kernel build profile with a positive source allowlist. It omits production display activation, the VirtIO-GPU driver, DMA/storage drivers, and the scheduler/process runtime.
- The profile leaves Limine's inherited framebuffer aperture unmapped and makes checkpoint painting a no-op. It copies only validated framebuffer metadata into a serial observation.
- PCI configuration writes are rejected before reaching ECAM or mechanism #1. Active BAR-sizing implementations are excluded from the profile; their public diagnostic entry points fail closed and increment an attempt counter. PCI enumeration reports only passive identities, assigned BAR bases and attributes; sizes remain unknown.
- The guest reads a fresh 32-hex run id from QEMU `fw_cfg` and emits run-bound serial records for firmware type, Limine framebuffer interval, all passive PCI identities/BAR observations, and write/probe counters.
- Added a QEMU TCG runner that pauses before the initial QMP snapshot, then captures the live QMP topology after firmware boot and guest completion. It records raw and normalized PCI topology, BAR extents, BDFs, bridge paths, logs, trace events, build map/marker, QEMU version/binary hash, and firmware hashes.
- Added a fail-closed verifier that joins the same-run QMP and guest records; checks device identities, BDFs, bridge paths, BAR bases/sizes/types, resource overlap, exact framebuffer ownership, run-id freshness, and bundle hashes; and rejects any `virtio_gpu_*` trace activity.
- Added a reproducible PowerShell entry point: `scripts/Phase9G5B.ps1`.

The implementation changes are profile-gated. The normal production GPU activation path and the Phase 9G.5 ownership gate were not changed.

## Controlled BIOS result

The completed BIOS run is `25f3302dadc54acc917cd12edf1bbbe7`. Its evidence bundle is at `build/verification/phase9g5b/run-25f3302dadc54acc917cd12edf1bbbe7/`; `manifest.json` records `REJECTED`, and `verification.json` records the rejection reason. The bundle binds a fresh run id to QMP, guest output, hashes, and the exact launch arguments.

The run used QEMU 11.0.50 (`v11.0.0-12631-g54e84cdc7a`), machine `pc-q35-9.2`, single-thread TCG, 512 MiB RAM, one vCPU, `-no-user-config`, `-nodefaults`, `-vga none`, no host display, and no passthrough or GL backend. It explicitly attached one Standard VGA at `0000:00:02.0` and one non-VGA `virtio-gpu-pci` at `0000:00:03.0`, with `disable-legacy=on` on VirtIO-GPU.

| Observation | QMP / guest result |
| --- | --- |
| Standard VGA | `1234:1111`, `0000:00:02.0`, root bus (`bridge_path=[]`) |
| Standard VGA BAR0 | Memory, base `0xfd000000`, size `0x01000000` (16 MiB), prefetchable |
| VirtIO-GPU | `1af4:1050`, display class `03:80`, `0000:00:03.0`, root bus (`bridge_path=[]`) |
| VirtIO-GPU resources | BAR1 `0xfebf1000 + 0x1000`; BAR4 `0xfe000000 + 0x4000` (64-bit, prefetchable) |
| Limine framebuffer | `[0xfd000000, 0xfd3e8000)`, 4,096,000 bytes, 1280×800, pitch 5120, 32 bpp |
| Guest passive PCI inventory | 6 devices, matching the live QMP inventory; both display devices uniquely identified |
| Guest safety counters | PCI configuration writes: 0; active BAR-sizing attempts: 0; all guest BAR sizes unknown |
| QEMU VirtIO-GPU trace | `virtio_gpu_features virgl 0` — feature negotiation; strict verifier rejected the run |

The observed framebuffer interval begins at BAR0 and ends below `0xfe000000`, the exclusive end of Standard VGA BAR0. The listed VirtIO-GPU resources do not overlap that interval. These observations prove the address relationship for this boot, but they do **not** make the run acceptable under the no-initialization restriction.

The guest's zero-write counter covers the diagnostic kernel only. The pre-firmware QMP snapshot reports unassigned BAR addresses (`-1`), while the live snapshot reports firmware-assigned addresses. The boot firmware therefore performed PCI resource assignment before the guest diagnostic; QMP does not attribute the individual configuration transactions. If “no PCI configuration writes” applies to firmware activity across the whole run, this BIOS setup is also disqualified. The guest diagnostic itself performed no configuration writes or active BAR sizing.

### Run artifacts and hashes

- QEMU executable SHA-256: `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`
- SeaBIOS `bios-256k.bin`: `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650`
- Standard VGA option ROM: `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472`
- Diagnostic ISO: `0a25e78827ad37679b95ef5452d9a4362f0026ae346572cd01fce82b778716a8`
- OVMF code image (hashed, not booted): `33090cc07675baa5190d9f1e84bf5176b33bcbfa9bacac522961150cdb6dbb2a`
- OVMF variables image (hashed, not booted): `5d2ac383371b408398accee7ec27c8c09ea5b74a0de0ceea6513388b15be5d1e`
- Kernel map SHA-256: `0fde908119ec6abeb3495882a0ad7ccf30288cc9aea393c4f14edd91d28ba25a`

The first harness attempt exposed Windows file sharing on QEMU's file-backed serial chardev and is retained as a partial diagnostic run. The runner was changed to capture serial through a pipe; the completed run above used that capture path. Neither run is a passing proof.

## UEFI assessment

GOP framebuffer base/size and PCI device-path provenance are only useful if firmware can expose the Standard VGA GOP without binding or initializing the separate VirtIO-GPU. No such exclusion or safe handoff capture was established for the installed OVMF image. The local firmware image did not provide a readable module inventory through the available read-only inspection path, and no UEFI VM was started. UEFI remains blocked rather than inheriting the BIOS BAR0 conclusion.

## Verification performed

- `.\scripts\Build.ps1 -FramebufferOwnershipDiagnostic` — **PASS**; kernel compiled, link-map/source allowlist audit passed, and the isolated BIOS/UEFI El Torito ISO was packaged and validated.
- `tests/phase9g5b_ownership_test.py` — **PASS**, 15 test methods. Negative cases cover wrong framebuffer owner, overlapping BARs, duplicate devices, missing resource sizes, mismatched BDFs, unexpected firmware, altered topology, PCI write/BAR-probe attempts, VirtIO feature negotiation, replayed run ids, stale and incomplete bundles, altered QMP evidence, and extra ambiguous files.
- BIOS QEMU TCG run — **REJECTED** by the strict runtime trace check described above.
- UEFI QEMU TCG run — **NOT RUN** because the firmware binding/ownership path could not be shown safe.
- No physical hardware, disk, passthrough, or normal production build/runtime was exercised by this phase.

## Go / no-go for Phase 9G.5C

**NO-GO.** Do not start Phase 9G.5C. The BAR0 correlation is positive, but the only complete run violated the explicit VirtIO-GPU no-initialization restriction, and UEFI provenance remains unestablished. Keep the existing activation safety gate unchanged until a controlled firmware/boot path both avoids VirtIO-GPU feature negotiation and supplies the required ownership evidence. No 9G.5C code was started.

## Source references

- QEMU [Standard VGA device](https://www.qemu.org/docs/master/specs/standard-vga.html) documents the `1234:1111` device and framebuffer BAR.
- QEMU [QMP `query-pci`](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html) exposes PCI identities and region resource data.
- QEMU [`virtio-gpu-base.c`](https://github.com/qemu/qemu/blob/master/hw/display/virtio-gpu-base.c#L1364-L1373) wires the `set_features` callback to the feature trace event; [the event declaration](https://github.com/qemu/qemu/blob/master/hw/display/trace-events#L684-L687) names and formats it.
- The EDK2 [OvmfPkgX64 build manifest](https://github.com/tianocore/edk2/blob/master/OvmfPkg/OvmfPkgX64.dsc) includes `VirtioGpuDxe`.
