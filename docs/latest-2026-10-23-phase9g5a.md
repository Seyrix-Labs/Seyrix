# Seyrix Phase 9G.5A — Framebuffer Independence Investigation

**Date:** 2026-10-23  
**Status:** Investigation complete; Phase 9G.5 remains blocked at the framebuffer ownership gate.  
**Scope:** Read-only repository and primary-source review. No code changes, tests, QEMU runs, GPU initialization/reset, PCI configuration writes, physical disk access, or passthrough.

## Decision

Use a controlled QEMU TCG profile with two distinct devices: QEMU Standard VGA as the firmware framebuffer provider and a separate non-VGA `virtio-gpu-pci` device as the future test backend. Prove the relationship with an external, run-bound evidence manifest built from QEMU's live QMP PCI resource map and cross-check it against the guest's read-only PCI snapshot and Limine framebuffer interval. For UEFI, add GOP-to-PCI device-path evidence when it can be collected without binding or initializing VirtIO-GPU. Keep the gate closed until every go criterion below passes.

This is a recommended verification design, not evidence that the current environment has passed the gate. QEMU TCG or a second display device alone is insufficient.

## Repository evidence and current blocker

- The Phase 9G.2 fixture currently uses `-vga none` and one `virtio-gpu-pci` device. Its BIOS/UEFI display tests therefore do not establish that Limine's inherited framebuffer belongs to an independent device. Source: [`phase9g2_qemu.py`](../tests/phase9g2_qemu.py).
- Seyrix's Limine framebuffer path records address, geometry, pitch, format, EDID, and available modes. It validates that the aperture is reserved as framebuffer memory; it does not record a PCI BDF, BAR index, GOP handle, or device path. The checked Limine protocol has no framebuffer-owner field.
- Seyrix passive PCI discovery reads the assigned BAR bases and types and explicitly leaves sizes unknown. Existing size-probe APIs are active configuration operations. The Phase 9G.4 report records the zero-write passive-discovery invariant and the active sizing/rollback quarantine rules.
- The framebuffer aperture and PCI function identity are therefore separate observations today. No existing repository evidence joins them into an ownership proof.

## Candidate approaches

### 1. Separate legacy framebuffer and modern VirtIO-GPU devices

**Candidate:** Explicitly disable automatic/default VGA creation, add one PCI QEMU `VGA` device, and add a distinct non-VGA `virtio-gpu-pci` device. Do not use `virtio-vga`: QEMU documents it as the VGA variant of VirtIO-GPU, so it does not provide independent device ownership. QEMU Standard VGA's PCI ID is `1234:1111`; its PCI Region 0 is the framebuffer aperture (16 MiB by default).

**Trust and proof obligations:** Trust the pinned QEMU binary/device model and launch harness. Query the live PCI tree and require the expected two distinct BDFs, models/IDs, and non-overlapping resource ranges. A BDF or device count only proves topology; ownership additionally requires matching the Limine physical framebuffer interval to Standard VGA Region 0.

**Limits/failures:** Firmware may select the VirtIO-GPU GOP instead; extra default or firmware-created display devices can make selection ambiguous. Any combined `virtio-vga`, missing/duplicate display function, unexpected BDF/model, or framebuffer range not uniquely mapped to the dedicated VGA aperture is a failure.

### 2. UEFI GOP and PCI device-path provenance

**Candidate:** Before `ExitBootServices`, a read-only UEFI audit can enumerate GOP handles, capture each current `FrameBufferBase`/`FrameBufferSize`, and associate the GOP handle with its PCI controller/device path and `EFI_PCI_IO_PROTOCOL.GetLocation()` result. The UEFI specification defines GOP framebuffer base/size and requires PCI GOP child handles to inherit the PCI device path.

**Trust and proof obligations:** Trust the selected firmware image and its GOP/driver-binding implementation. Require a unique GOP whose base and active byte interval agree with Limine and whose PCI location/path resolves to the dedicated VGA BDF observed by QMP and the guest. The audit must not call `SetMode`, `Blt`, PCI writes, or device reset.

**Limits/failures:** This is UEFI-only; BIOS/VBE has no equivalent standard GOP handle path. Limine does not retain the GOP handle/device path in its protocol response, and the EFI system-table pointer alone does not restore boot-service handle relationships after handoff. A pre-handoff helper or bootloader extension would be needed. Stock OVMF source includes both QEMU video and VirtIO-GPU drivers, so a strict no-VirtIO-touch UEFI profile must pin/audit firmware that does not bind the VirtIO-GPU driver. Missing, virtualized, non-PCI, ambiguous, or mismatching GOP provenance fails closed.

### 3. Additional Limine ownership information

**Finding:** The current protocol exposes framebuffer count, address, dimensions, pitch, pixel format, optional EDID, and modes. Its framebuffer memory-map classification says where the aperture is reserved, not which PCI function owns it. No direct owner metadata was found in the checked protocol/header.

**Trust and proof obligations:** A future Limine extension could carry a firmware owner token only if its producer documents and validates that token, and Seyrix pins a compatible protocol revision. A local Limine fork or private undocumented field would itself become a new trusted component.

**Limits/failures:** Current Limine data cannot prove ownership indirectly from mode count, EDID, or memory-map type. Adding an extension does not help BIOS unless it provides another trustworthy provenance source. Treat missing/unknown extension revisions as no proof.

### 4. Joint QEMU, firmware, and read-only guest evidence

**Candidate:** Join (a) the exact QEMU/firmware launch profile, (b) QMP's live PCI/resource view, (c) optional pre-handoff GOP provenance, and (d) guest observations of Limine's physical framebuffer interval and passive PCI identities/BAR bases.

**Trust and proof obligations:** Trust the pinned QEMU model and the evidence runner; verify all views refer to one run. Require Limine's computed interval `[physical, physical + pitch*height)` to match the dedicated VGA BAR0 base and fit wholly in its QMP-reported Region 0. Require the guest-read BAR base and BDF/IDs to match QMP, and require no overlapping VirtIO-GPU region or competing display function. Keep PCI discovery read-only.

**Limits/failures:** QEMU/TCG is a virtual-platform proof only. The QEMU binary, firmware, launch arguments, and host evidence runner remain in the trust base. A mismatch, incomplete observation, multiple candidate owners, or changed firmware/device topology means no ownership proof.

### 5. BAR extents without active sizing writes

**Finding:** QEMU QMP `query-pci` reports each device's BDF/identity and PCI regions, including BAR index, I/O-vs-memory type, guest-physical address, and size. For this controlled TCG environment, those live QEMU resource extents can replace active guest BAR-sizing writes.

**Trust and proof obligations:** Pin and audit the QEMU version/QMP schema; capture `query-pci` from the running VM; compare the reported base with the guest's passive BAR read; and associate the size with the corresponding QEMU model's documented region. This is host-side read-only introspection, not a guest BAR probe.

**Limits/failures:** This does not establish physical-machine BAR sizes and must not be generalized beyond the pinned QEMU model. Missing/zero/unsupported region data, schema/parser drift, BAR reassignment, or guest/QMP disagreement is a no-go. Do not call `pci_probe_bar_size`, `pci_probe_mmio_bar_size`, or mapping APIs to compensate.

### 6. Narrow virtual-platform ownership manifest

**Finding:** A manifest can make the evidence repeatable and fail closed if it is an evidence bundle, not a self-asserted owner flag. It should bind the QEMU binary/version, machine/TCG mode, firmware hashes, exact device profile, live QMP topology and BAR extents, guest run ID, Limine interval, guest passive PCI snapshot, and optional GOP-to-PCI mapping.

**Trust and proof obligations:** The host runner must derive the resource map from live QMP, validate it against the launch plan, and bind it to the same guest run/logs. The guest's observations must independently match the manifest. If guest code will use the manifest as an ownership gate, pin/verify the schema/profile (or a signature rooted in the kernel) and still cross-check guest PCI state; a checksum traveling beside an arbitrary manifest is not authentication.

**Limits/failures:** The manifest cannot prove the host/QEMU process is honest or protect against a malicious host; it proves the controlled virtual configuration under the declared trust base. Stale, unsigned/unpinned, replayed, incomplete, mismatching, or manually authored evidence fails closed. A host-only manifest is a test verdict, not an in-kernel safety signal.

## Verification strategy for a later approved step

1. Pin QEMU and firmware binaries and hashes. Use TCG explicitly, no passthrough, no host-GPU/3D backend, and no automatic devices. Add explicit IDs to one Standard VGA PCI device and one non-VGA `virtio-gpu-pci`; reject `virtio-vga` and extra display devices.
2. For UEFI provenance, use firmware audited to expose the Standard VGA GOP without binding the VirtIO-GPU driver. If that cannot be guaranteed, use the BIOS/VBE path with QMP mapping as the provenance source, or stop. Do not assume firmware flags or device order establish the owner.
3. Capture live QMP `query-pci` after firmware resource assignment. Record actual BDFs, IDs, BAR indices/types/bases/sizes, bridge paths, and QEMU device IDs. Do not derive size from guest writes.
4. Have the guest emit only read-only PCI identity/BAR-base observations and Limine's computed framebuffer physical interval/memory-map classification. The probe must not initialize/reset VirtIO-GPU, touch its BARs/status/queues, write PCI configuration, enable bus mastering, or perform BAR sizing.
5. Join QMP, firmware, and guest outputs with a per-run identifier. Accept only the unique exact VGA BAR0 match and an independent VirtIO-GPU function with no overlapping framebuffer aperture. Preserve the raw QMP response, firmware audit, guest log, and hashes as the single active report's evidence.

## Go / no-go criteria

**Go to a separately approved Phase 9G.5 implementation only when all are true:**

- The pinned TCG profile has exactly one dedicated Standard VGA PCI function and a separate non-VGA VirtIO-GPU function; no combined `virtio-vga`, passthrough, host GPU backend, or unexpected display function is present.
- QMP live BAR data and the guest's passive PCI snapshot agree on device identity/BDF and BAR base. QMP identifies Standard VGA Region 0 as the framebuffer aperture, and the entire Limine physical interval matches its base and is contained in its extent.
- UEFI GOP provenance agrees with the same VGA function when using UEFI; otherwise the report names the BIOS/QMP-only provenance path. Firmware does not initialize or reset the VirtIO-GPU in the chosen profile.
- The run-bound manifest/evidence bundle validates every field and records no PCI config writes, active BAR sizing, DMA, VirtIO-GPU initialization/reset, passthrough, or physical-device access.
- Existing PCI passive-discovery, DMA ownership/quarantine, Display Core lifecycle, and Limine aperture-reservation invariants remain unchanged.

**No-go and remain blocked** if any required datum is missing or ambiguous, only device count/PCI ID/boot flags/hypervisor detection support the claim, the framebuffer points into RAM or the VirtIO device, QMP and guest disagree, firmware ownership is unknown, or proving the relationship requires a guest configuration write, BAR sizing probe, GPU init/reset, DMA, or passthrough. Phase 9G.5 must not bypass this gate.

## Sources reviewed

- [QEMU Standard VGA device and PCI regions](https://www.qemu.org/docs/master/specs/standard-vga.html)
- [QEMU VirtIO-GPU variants and 2D backend](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html)
- [QEMU QMP `query-pci` and PCI region schema](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html)
- [UEFI Graphics Output Protocol](https://uefi.org/specs/UEFI/2.10/12_Protocols_Console_Support.html)
- [UEFI PCI Bus Support](https://uefi.org/specs/UEFI/2.10/14_Protocols_PCI_Bus_Support.html)
- [Limine boot protocol framebuffer response](https://github.com/limine-bootloader/limine-protocol/blob/trunk/PROTOCOL.md)
- [EDK II OVMF firmware driver inventory](https://github.com/tianocore/edk2/blob/master/OvmfPkg/OvmfPkgIa32X64.fdf)
