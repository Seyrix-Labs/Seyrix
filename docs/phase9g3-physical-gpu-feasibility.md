# Phase 9G.3 — Physical GPU feasibility investigation

**Investigation date:** 2026-10-22
**Source:** Separate read-only Seyrix task, “Investigate RTX 5070 Ti support”
**Scope:** Feasibility and prerequisite analysis; no implementation

This document preserves the Phase 9G.3 investigation completed outside the
repository. It records the source task's findings and evidence. The investigation
ran no tests, did not initialize a GPU, did not access PCI BARs for sizing, and
did not access or modify a physical disk. It reviewed saved Phase 9G.2 results;
those results are not Phase 9G.3 test executions.

## Repository state inspected

The investigation inspected revision
`6bc75a249d5363def6c33f5a1d9fcf273822558b` on branch
`phase8b5-physical-usb-preflight`, two commits ahead of its upstream branch.
Its working tree contained uncommitted Phase 9G.2 implementation and report
work, plus Phase 8B.5 artifacts. The investigation left that work untouched.
The repository's PCI, DMA, paging, framebuffer, Display Core, VirtIO-GPU, Aero,
and related documentation were reviewed.

## RTX 5070 Ti assessment

The Windows PnP inventory observed an NVIDIA GeForce RTX 5070 Ti with device ID
`10DE:2C05`, subsystem `1458:41AA`, revision `A1`. This does not identify the
firmware framebuffer owner or establish whether an unreported integrated GPU
exists.

NVIDIA identifies the RTX 5070 family as Blackwell and lists device ID `2C05`
in its open GPU kernel module repository. The product family specifications
list 16 GB GDDR7 and DisplayPort/HDMI support; exact board ports depend on the
add-in-board model. The investigation reviewed NVIDIA repository tag
`615.78.08` at commit `4bfe30bb78e7364959e59c16cfefd88e8c14670e` and observed
its `main` at `ca2d03e6fafd4d4b56b383497d931c25b283bfcf`.

The open modules are useful as Linux driver references for resource management,
GSP communication, and modesetting integration. They depend on Linux kernel
interfaces and matching proprietary user-space components and GSP firmware;
substantial kernel-module components are distributed as prebuilt binaries.
The reviewed source did not provide a documented, stable standalone
Seyrix-to-GSP interface or a complete public display-engine initialization and
recovery contract. Blackwell's GSP requirement and release-specific firmware
coupling add to that gap. The report therefore found public sources
**insufficient to design a reliable minimal standalone RTX 5070 Ti display
driver**. A 2D-only driver would avoid 3D acceleration but still require device
initialization, memory management, connector discovery, link training, mode
handling, and recovery.

References reviewed:

- [NVIDIA RTX 5070 family specifications](https://www.nvidia.com/en-us/geforce/graphics-cards/50-series/rtx-5070-family/)
- [NVIDIA open GPU kernel modules, tag 615.78.08](https://github.com/NVIDIA/open-gpu-kernel-modules/blob/615.78.08/README.md)
- [NVIDIA kernel-module guide](https://docs.nvidia.com/datacenter/tesla/driver-installation-guide/610/kernel-modules.html)
- [NVIDIA firmware extraction tool, tag 615.78.08](https://github.com/NVIDIA/open-gpu-kernel-modules/blob/615.78.08/nouveau/extract-firmware-nouveau.py)

## Candidate comparison and recommendation

| Candidate | Investigation assessment |
| --- | --- |
| NVIDIA RTX 5070 Ti / Blackwell | Currently impractical or insufficiently documented as Seyrix's first physical driver. GSP, release-coupled firmware/components, discrete VRAM, and incomplete standalone initialization/recovery documentation make it the highest-risk candidate. |
| Intel integrated graphics | Feasible after substantial prerequisites on a specifically identified generation and test system. Unified system memory avoids a discrete VRAM pool, but GPU address translation, pinning, coherency, firmware, and generation-specific display setup remain. No Intel adapter was identified in the inspected host inventory. |
| AMD Radeon | Feasible after substantial prerequisites. AMD Display Core sources describe display objects, page-flip interrupts, VBlank, and completion handling, but generation breadth, possible display firmware, discrete VRAM, and GPU virtual memory remain significant work. No AMD adapter was identified. |

The report recommended a generation-specific Intel integrated GPU on a separate
test system as the first physical target class, after confirming hardware,
firmware, board routing, and a recovery setup. This was a recommendation, not
authorization to initialize hardware. AMD remained a possible later target.

References reviewed:

- [AMD Display Core documentation](https://docs.kernel.org/gpu/amdgpu/display/index.html)
- [AMD display interrupt documentation](https://docs.kernel.org/gpu/amdgpu/display/display-manager.html)
- [Intel i915 documentation](https://docs.kernel.org/gpu/i915.html)
- [DRM/KMS presentation semantics](https://docs.kernel.org/gpu/drm-kms.html)

## Seyrix prerequisite gaps

The investigation found useful existing foundations in ACPI PCI discovery,
interrupt routing, BAR mapping, PMM/VMM, DMA allocation and quarantine, the
Limine framebuffer backend, and the versioned Display Core. The normal
production build had no physical GPU backend.

It recorded these blockers for physical GPU work:

- PCI enumeration reads IDs, class, capabilities, and assigned BAR values,
  but `pci_get_bar()` and `pci_mmio_bar()` determine sizes by disabling decode
  and writing all ones to BAR registers. They cannot serve as a read-only
  inventory path.
- No IOMMU/DMAR/IVRS implementation was found. DMA allocations are contiguous
  kernel pages, capped at 256 pages per allocation, with permanent quarantine.
  The kernel cannot isolate uncertain GPU DMA from other physical memory.
- The Display Core limits buffers to 5 MiB and modes to 1280×1024; a tight
  1920×1080 XRGB buffer already exceeds the buffer limit. GPU-visible mapping,
  cache policy, ownership, and release rules were not defined.
- There was no GPU firmware loader, modeset driver, reset path, or demonstrated
  method to restore the firmware display after native modesetting.
- Limine supplied an active framebuffer description, not connector inventory,
  a complete mode list, or a VBlank source. Generic MSI/MSI-X and INTx services
  existed without GPU-specific interrupt meanings or VBlank handling.

## Tearing and recovery findings

The source review traced physical tearing to Aero composing in memory and then
`GFX_PRESENT` copying into the one active Limine framebuffer without scanout
synchronization. A CPU fence, software backbuffer copy, or command-completion
fence does not establish VBlank. The investigation required future presentation
contracts to distinguish scanout activation, VBlank, old-buffer release, and
device quiescence. It did not claim that a future driver automatically
eliminates tearing; that requires physical validation at the selected display
modes.

The investigation marked the first PCI configuration write or MMIO register
write as the boundary where hardware work stops being read-only. Before that
boundary, it recommended a dedicated rig, independent serial logging, a known
good recovery boot, and a tested external recovery path. If reset or DMA
quiescence cannot be confirmed, exposed buffers must remain retained or
quarantined; firmware display restoration must not be assumed.

## Feasibility verdict

- **No-go:** Do not start native RTX 5070 Ti initialization from the available
  documentation and current Seyrix infrastructure.
- **Go:** Continue isolated QEMU TCG VirtIO-GPU work as a display-core test path;
  saved Phase 9G.2 BIOS/UEFI results are emulator evidence only and establish
  no physical VBlank behavior.
- **Preferred future target:** A specifically identified Intel integrated GPU
  on an isolated system, subject to generation-specific review and a separate
  hardware authorization.
- **Unresolved:** Firmware framebuffer ownership on the inspected host, exact
  RTX board resources and routing, availability of a suitable Intel/AMD test
  platform, firmware redistribution terms for a selected device, and a
  verified physical reset/recovery path.

This investigation was a feasibility review only. Its recommendations do not
authorize physical GPU access, configuration writes, MMIO, mode changes, or
firmware loading.
