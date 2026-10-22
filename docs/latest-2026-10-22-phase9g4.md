# Seyrix — Phase 9G.4: GPU Infrastructure Hardening

**Date:** 2026-10-22
**Status:** M0–M2 complete and checkpointed. M3–M6 remain. Session and global DMA quotas are not selected yet.
**Scope:** Infrastructure only. VirtIO-GPU execution remains isolated to QEMU TCG; no physical GPU backend or Aero integration is enabled.

## Checkpoints and preserved history

| Commit | Contents |
| --- | --- |
| `52488f0` | Phase 9G.2 VirtIO-GPU checkpoint and its then-active report |
| `8f3a305` | Phase 9G.3 source-based feasibility investigation; work was completed outside the repository |
| `4413ee4` | M1 PCI passive-discovery, BAR probing, and mapping hardening |
| `cc84d43` | M1 follow-up: verified BAR-probe rollback and resource quarantine |
| `8a94f2e` | M2 PMM pinning, DMA ownership, and quarantine |

The Phase 9G.3 historical document is [phase9g3-physical-gpu-feasibility.md](phase9g3-physical-gpu-feasibility.md). It records source-based investigation only; it does not claim physical GPU tests. Phase 8B.5 untracked artifacts and its acceptance report were not staged, edited, or removed. Nothing was pushed.

Before implementation, Phase 9G.2 verification was rerun: `tests/VirtioGpuProtocolHost.ps1`, `tests/Phase9G2Qemu.ps1`, `tests/DisplayHost.ps1`, `tests/Phase8FHost.ps1`, `tests/Phase9EHost.ps1`, and the standard-profile warning-as-error compile check all passed.

## M1 — PCI discovery and resource mapping

Passive PCI enumeration retains assigned BAR base/type information and leaves BAR size unknown. It performs configuration reads only. Active BAR sizing is a separate operation that serializes probes, rejects unsafe bus-mastering state, verifies decoder disable before touching BARs, and verifies exact BAR and command restoration. If restoration cannot be proven, the PCI function is permanently quarantined for the boot and later probes/mappings fail closed. A sizing read whose address bits still equal the assigned BAR address is rejected as ambiguous, so an ignored successful config write cannot turn the assigned base into a size. Mapping requires a sized descriptor and checks bounds, overlap, physical/RAM conflicts, borrowed-map ownership, and quarantine. I/O BAR mapping fails closed.

Actual M1 checks: `tests/Pci.ps1`; `tests/AhciHost.ps1`; `tests/NvmeHost.ps1`; `tests/VirtioHost.ps1`; Phase 6B2 runtime ECAM and legacy configuration runs; and BIOS/UEFI xHCI USB interrupt scenarios. The updated PCI fixture verifies zero configuration writes during passive discovery; decoder-disable readback; successful-no-effect BAR sizing; I/O and 64-bit sizing; exact restoration; and quarantine after unverifiable BAR/command restoration. On 2026-10-22, `tests/Pci.ps1` passed both passive/active PCI and mapping suites. `tests/Phase6B2.ps1 -RuntimeOnly` exited 0: ECAM and legacy BIOS 64/128/256 MiB and UEFI 128/256 MiB passed; its BIOS USB-only Both, MSI, and INTx Ring3 cases passed at 128 MiB with exact PMM recovery. A separately recorded `tests/UsbKeyboard.ps1` run passed BIOS INTx/MSI and UEFI INTx. The Phase6B2 script's final production build/link/ISO audits passed. UEFI 64 MiB did not reach the kernel because Limine ran out of memory; it is recorded as unsupported, not a Seyrix pass.

## M2 — pinned DMA ownership and quarantine

PMM now tracks eligible and allocated frames, two-bit saturating pin counts, and deferred frees. A page freed while pinned remains allocated until its final unpin. DMA allocations are zeroed, pinned, and recorded with separate physical and device-visible addresses. Because no IOMMU implementation is verified, current device addresses are identity addresses and provide no DMA isolation. SG lists pin each page, retain a stable generation-tagged record, and validate list contents at ownership transitions. Uncertain or corrupted SG state remains pinned and quarantined. The xHCI page ledger now records both address kinds and CPU/device/quarantined ownership; CPU mappings resolve through the recorded physical address. Controller pages are released only after verified quiescence and bus-master disable.

AHCI, NVMe, VirtIO Block, VirtIO-GPU queue/backing, and xHCI paths now use explicit device addresses and retain allocations through their hardware lifetimes. Reset, IRQ, or bus-master uncertainty fails closed and preserves potentially device-visible memory. Process teardown is modeled by the PMM deferred-free tests; it cannot reclaim a page while DMA pins remain.

### Preliminary memory accounting

- PMM metadata uses five bitmaps: `5 * ceil(frame_count / 8)` bytes, rounded up to a page boundary. The maps are eligibility, allocation, low/high pin-count bits, and deferred-free state. Overflow in memory-map ranges and metadata sizing is rejected.
- The DMA registry reserves 320 region records. This covers the current calculated maximum of 256 AHCI, 14 NVMe, 24 VirtIO Block, and 3 VirtIO-GPU allocations, with 23 spare records. The separate SG registry has 64 generation-tagged slots.
- Each of two xHCI controller records can track up to 128 pinned DMA pages (512 KiB per controller). Its current address-and-state ledger is 24 bytes per entry on this x86-64 build, or up to 6 KiB for both controllers.
- These are implementation costs, not quota values. The proposed 100 MiB session and 128 MiB global limits remain candidates. M3 must validate actual RAM cases, PMM reserves, allocator metadata, and simultaneous multi-buffer use before selecting policy.

The Phase 6B2 PCI/xHCI QEMU matrix recorded PMM free pages as baseline/final: ECAM BIOS 64 MiB `14455/14453`, 128 MiB `30805/30803`, 256 MiB `63504/63502`; ECAM UEFI 128 MiB `18762/18760`, 256 MiB `51461/51459`; legacy BIOS 64 MiB `14457/14455`, 128 MiB `30807/30805`, 256 MiB `63506/63504`; legacy UEFI 128 MiB `18764/18762`, 256 MiB `51463/51461`. Each successful case returned exactly two architecture page-table frames. M3 will rerun the relevant matrix against the completed M2 ledger and account for display buffers before choosing quotas.

## M2 verification

| Check | Result |
| --- | --- |
| `tests/DmaHost.ps1` | PASS: pin saturation, deferred free, ownership transitions, constrained allocation, stale handles, SG teardown, permanent uncertain-DMA quarantine |
| `tests/AhciHost.ps1` | PASS: 180 lifecycle cases plus physical diagnostic and link-recovery models; write failure/no-retry/ownership checks |
| `tests/NvmeHost.ps1` | PASS: queue, timeout, fatal, release/quarantine, write-failure and retirement-guard cases |
| `tests/VirtioHost.ps1` | PASS: 270 lifecycle cases; write-failure/no-retry/ownership checks |
| `tests/UsbTopology.ps1` | PASS: production topology/storage/mouse cases, timeout quarantine, partial initialization and DMA retirement/reuse |
| `tests/DisplayHost.ps1` | PASS: Display ABI validation, handles, leases, limits, copy faults, lifecycle, teardown and PMM recovery |
| `tests/VirtioGpuProtocolHost.ps1` | PASS: VirtIO-GPU wire layout, PCI capabilities, queues, responses, EDID and formats |
| `tests/Phase9G2Qemu.ps1` | PASS: isolated TCG BIOS and UEFI, two-buffer replacement, resource teardown and screenshots |
| `tests/UsbKeyboard.ps1` | PASS: production BIOS INTx, BIOS MSI, and UEFI INTx at 128 MiB; exact PMM recovery |
| `scripts/Build.ps1 -VirtioGpuTest -BootCheckpoint 0` | PASS: warning-as-error kernel build and BIOS/UEFI boot entries in the isolated `build/virtio-gpu-test/` ISO |
| `scripts/Build.ps1 -BootCheckpoint 0`; `scripts/New-Image.ps1` | PASS: production kernel build and canonical `build/seyrix.iso` generation; GPU test builds used the separate ISO path |
| `git diff --check` | PASS; Git printed a line-ending normalization warning for `tests/virtio_host.c`, with no whitespace errors |

The first isolated compile after the xHCI address rename found one stale local identifier, `command`; it was corrected and the isolated kernel build passed on retry. No unresolved M2 memory-safety or DMA-lifetime issue remains in the tested paths. QEMU results are emulator-only. No physical GPU, physical disk, passthrough device, or physical display mode was used.

## Remaining milestones and risks

- **M3:** Add the opt-in versioned Display capability interface while preserving Display ABI v1 byte-for-byte; complete RAM and buffer accounting; choose and document session/global quotas only from that evidence.
- **M4:** Add reusable backend/resource lifecycle support with reset-timeout and allocation-failure cases.
- **M5:** Extend deterministic fault injection for stale completions, process teardown, and uncertain DMA. Verify that no possibly device-accessible page is freed early.
- **M6:** Run the full BIOS/UEFI QEMU and host regression suite, production build/link audits, confirm the canonical production ISO was not replaced by GPU test output, and finalize this report with all executed tests, memory policy, limitations, and remaining risks.

Display ABI v1 remains unchanged. Limine framebuffer, Aero, GFX, USB, storage, and process behavior remain compatibility requirements. There is no verified IOMMU, no physical GPU backend, and no Phase 9G.5 work or Aero/VirtIO-GPU integration in this phase. Any unresolved DMA-lifetime, PCI-resource, memory-safety, or ABI-compatibility issue blocks the next milestone.
