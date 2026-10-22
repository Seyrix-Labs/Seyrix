# Seyrix — Phase 9G.4: GPU Infrastructure Hardening

**Date:** 2026-10-22
**Status:** M0–M6 complete and checkpointed.
**Scope:** Infrastructure only. VirtIO-GPU execution remains isolated to QEMU TCG; no physical GPU backend or Aero integration is enabled.

## Checkpoints and preserved history

| Commit | Contents |
| --- | --- |
| `52488f0` | Phase 9G.2 VirtIO-GPU checkpoint and its then-active report |
| `8f3a305` | Phase 9G.3 source-based feasibility investigation; work was completed outside the repository |
| `4413ee4` | M1 PCI passive-discovery, BAR probing, and mapping hardening |
| `cc84d43` | M1 follow-up: verified BAR-probe rollback and resource quarantine |
| `8a94f2e` | M2 PMM pinning, DMA ownership, and quarantine |
| `534dc59` | M3 opt-in Display ABI v2 and validated quota policy |
| `6fc2707` | M4 backend lifecycle and control-DMA quarantine |
| `d63a8c6` | M5 Display Core teardown and uncertain-completion fault coverage |

The Phase 9G.3 historical document is [phase9g3-physical-gpu-feasibility.md](phase9g3-physical-gpu-feasibility.md). It records source-based investigation only; it does not claim physical GPU tests. Phase 8B.5 untracked artifacts and its acceptance report were not staged, edited, or removed. Nothing was pushed.

Before implementation, Phase 9G.2 verification was rerun: `tests/VirtioGpuProtocolHost.ps1`, `tests/Phase9G2Qemu.ps1`, `tests/DisplayHost.ps1`, `tests/Phase8FHost.ps1`, `tests/Phase9EHost.ps1`, and the standard-profile warning-as-error compile check all passed.

## M1 — PCI discovery and resource mapping

Passive PCI enumeration retains assigned BAR base/type information and leaves BAR size unknown. It performs configuration reads only. Active BAR sizing is a separate operation that serializes probes, rejects unsafe bus-mastering state, verifies decoder disable before touching BARs, and verifies exact BAR and command restoration. If restoration cannot be proven, the PCI function is permanently quarantined for the boot and later probes/mappings fail closed. A sizing read whose address bits still equal the assigned BAR address is rejected as ambiguous, so an ignored successful config write cannot turn the assigned base into a size. Mapping requires a sized descriptor and checks bounds, overlap, physical/RAM conflicts, borrowed-map ownership, and quarantine. I/O BAR mapping fails closed.

Actual M1 checks: `tests/Pci.ps1`; `tests/AhciHost.ps1`; `tests/NvmeHost.ps1`; `tests/VirtioHost.ps1`; Phase 6B2 runtime ECAM and legacy configuration runs; and BIOS/UEFI xHCI USB interrupt scenarios. The updated PCI fixture verifies zero configuration writes during passive discovery; decoder-disable readback; successful-no-effect BAR sizing; I/O and 64-bit sizing; exact restoration; and quarantine after unverifiable BAR/command restoration. On 2026-10-22, `tests/Pci.ps1` passed both passive/active PCI and mapping suites. `tests/Phase6B2.ps1 -RuntimeOnly` exited 0: ECAM and legacy BIOS 64/128/256 MiB and UEFI 128/256 MiB passed; its BIOS USB-only Both, MSI, and INTx Ring3 cases passed at 128 MiB with exact PMM recovery. A separately recorded `tests/UsbKeyboard.ps1` run passed BIOS INTx/MSI and UEFI INTx. The Phase6B2 script's final production build/link/ISO audits passed. UEFI 64 MiB did not reach the kernel because Limine ran out of memory; it is recorded as unsupported, not a Seyrix pass.

## M2 — pinned DMA ownership and quarantine

PMM now tracks eligible and allocated frames, two-bit saturating pin counts, and deferred frees. A page freed while pinned remains allocated until its final unpin. DMA allocations are zeroed, pinned, and recorded with separate physical and device-visible addresses. Because no IOMMU implementation is verified, current device addresses are identity addresses and provide no DMA isolation. SG lists pin each page, retain a stable generation-tagged record, and validate list contents at ownership transitions. Uncertain or corrupted SG state remains pinned and quarantined. The xHCI page ledger now records both address kinds and CPU/device/quarantined ownership; CPU mappings resolve through the recorded physical address. Controller pages are released only after verified quiescence and bus-master disable.

AHCI, NVMe, VirtIO Block, VirtIO-GPU queue/backing, and xHCI paths now use explicit device addresses and retain allocations through their hardware lifetimes. Reset, IRQ, or bus-master uncertainty fails closed and preserves potentially device-visible memory. Process teardown is modeled by the PMM deferred-free tests; it cannot reclaim a page while DMA pins remain.

### Preliminary memory accounting before M3

- PMM metadata uses five bitmaps: `5 * ceil(frame_count / 8)` bytes, rounded up to a page boundary. The maps are eligibility, allocation, low/high pin-count bits, and deferred-free state. Overflow in memory-map ranges and metadata sizing is rejected.
- The DMA registry reserves 320 region records. This covers the current calculated maximum of 256 AHCI, 14 NVMe, 24 VirtIO Block, and 3 VirtIO-GPU allocations, with 23 spare records. The separate SG registry has 64 generation-tagged slots.
- Each of two xHCI controller records can track up to 128 pinned DMA pages (512 KiB per controller). Its current address-and-state ledger is 24 bytes per entry on this x86-64 build, or up to 6 KiB for both controllers.
- These are implementation costs, not quota values. The proposed 100 MiB session and 128 MiB global limits remain candidates. M3 must validate actual RAM cases, PMM reserves, allocator metadata, and simultaneous multi-buffer use before selecting policy.

The Phase 6B2 PCI/xHCI QEMU matrix recorded PMM free pages as baseline/final: ECAM BIOS 64 MiB `14455/14453`, 128 MiB `30805/30803`, 256 MiB `63504/63502`; ECAM UEFI 128 MiB `18762/18760`, 256 MiB `51461/51459`; legacy BIOS 64 MiB `14457/14455`, 128 MiB `30807/30805`, 256 MiB `63506/63504`; legacy UEFI 128 MiB `18764/18762`, 256 MiB `51463/51461`. Each successful case returned exactly two architecture page-table frames. M3 reran the matrix after its larger static ledgers and selected the quotas documented below.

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

## M3 — versioned display capabilities and memory policy

Display ABI v1 constants, structures, sizes, limits, and the meaning of its `reserved` field remain unchanged. ABI v2 is opt-in through request-header version 2 and uses a separate 104-byte capability structure. Mode enumeration is filtered by ABI version; v1 sessions cannot acquire v2-only modes, and session operations reject a version mismatch. The host tests preserve a nonzero v1 reserved sentinel and verify v1/v2 mode and session separation.

The validated limits are **32 MiB per v2 buffer**, **96 MiB per v2 session**, **112 MiB of v2 display backing globally**, and **128 MiB combined for v1 and v2 backing**. Existing v1 limits remain 5 MiB per buffer, 10 MiB per session, and 16 MiB globally. These are hard accounting ceilings, not guaranteed allocations on every RAM profile. Allocation accounting rounds each buffer up to pages and every PMM allocation atomically preserves the 8 MiB free-frame reserve. Under memory pressure the allocator can deny a request before any quota is consumed; partial failures roll back only pages that were never published to a device.

The 96 MiB session ceiling accommodates three tightly packed 3840×2160 XRGB8888 buffers: each is 33,177,600 bytes (31.640625 MiB), and the page-rounded triple is 24,300 pages or 99,532,800 bytes (94.921875 MiB). That leaves 1.078125 MiB under the session ceiling. The v2 global quota permits that triple plus additional independently accounted v2 buffers while retaining the separate v1 account; the combined cap prevents their sum exceeding 128 MiB.

The v2 Display Core page ledger has 12 buffer slots × 8,192 page entries × 8 bytes = 786,432 bytes (768 KiB) of static page-address storage. The VirtIO-GPU scatter/gather backing ledger is 8,192 × 16 bytes = 131,072 bytes (128 KiB). The enlarged maximum attach request is 131,104 bytes and uses 33 command-DMA pages; with one response and one queue-ring page the control-DMA allocation is 35 pages (140 KiB, 0.1367 MiB). These static arrays and the PMM bitmap metadata are included in the built kernel image/RAM matrix; control-DMA pages consume free PMM frames but are outside client-buffer quotas. The PMM uses five bitmaps, each `ceil(frame_count/8)` bytes, rounded together to pages: 3 pages at 64 MiB, 5 pages at 128 MiB, and 10 pages at 256 MiB in this matrix.

After the M3 changes, the updated Phase 6B2 matrix reported baseline/final free PMM frames as follows. Successful cases released exactly two architecture page-table frames. Subtracting the 2,048-page reserve from each **final** value gives the post-reserve upper bound shown; runtime driver/control allocations and other consumers further reduce what a display request can obtain.

| Backend / firmware | RAM | Baseline/final free pages | Beyond 8 MiB reserve |
| --- | ---: | ---: | ---: |
| ECAM BIOS | 64 MiB | `14282/14280` | 12,232 pages / 47.781 MiB |
| ECAM BIOS | 128 MiB | `30632/30630` | 28,582 pages / 111.648 MiB |
| ECAM BIOS | 256 MiB | `63331/63329` | 61,281 pages / 239.379 MiB |
| ECAM UEFI | 128 MiB | `18588/18586` | 16,538 pages / 64.602 MiB |
| ECAM UEFI | 256 MiB | `51287/51285` | 49,237 pages / 192.332 MiB |
| Legacy BIOS | 64 MiB | `14284/14282` | 12,234 pages / 47.789 MiB |
| Legacy BIOS | 128 MiB | `30634/30632` | 28,584 pages / 111.656 MiB |
| Legacy BIOS | 256 MiB | `63333/63331` | 61,283 pages / 239.387 MiB |
| Legacy UEFI | 128 MiB | `18590/18588` | 16,540 pages / 64.609 MiB |
| Legacy UEFI | 256 MiB | `51289/51287` | 49,239 pages / 192.340 MiB |

UEFI at 64 MiB is unsupported before Seyrix kernel startup because Limine reports high-memory allocator exhaustion; it is not counted as a kernel pass. A 4K triple-buffer set fits within the 96 MiB policy but cannot fit in the 47.781 MiB post-reserve low-RAM bound. Two such buffers only narrowly fit the 64.602 MiB UEFI 128 MiB bound before runtime control allocations, so availability is not promised there. Three 2560×1440 XRGB8888 buffers total 42.188 MiB and fit the 64 MiB BIOS post-reserve bound, subject to other allocations. The PMM reserve-preserving allocator provides the safety condition independently of the quota ceiling.

M3 verification: `tests/DisplayHost.ps1`, `tests/DmaHost.ps1`, and `tests/VirtioGpuProtocolHost.ps1` passed; `scripts/Build.ps1 -BootCheckpoint 0` passed; `tests/Phase9G2Qemu.ps1` passed in BIOS and UEFI QEMU TCG using its separate `build/virtio-gpu-test/seyrix-virtio-gpu-test.iso`; and the updated `tests/Phase6B2.ps1 -RuntimeOnly` passed the ECAM/legacy BIOS 64/128/256 MiB and UEFI 128/256 MiB matrix plus its USB interrupt and production ELF/initramfs/build/link/ISO checks. The first updated matrix attempt failed in the test harness when a partial ANSI CSI sequence obscured the pre-kernel Limine panic prefix; the classifier was corrected to normalize an incomplete trailing sequence and the full rerun passed. `git diff --check` passed with a line-ending normalization warning for `tests/display_host.py`. The post-run canonical production ISO was `build/seyrix.iso`, 5,509,120 bytes, SHA-256 `5D44927982DAD5DFD9F76B1A6E16AC250CC2D89C4BC10708BEAE745EDF8281CA`; the isolated GPU test ISO remained at its separate path. An independent read-only ABI/memory review found no concrete blocker. This report does not claim physical GPU testing.

The first isolated compile after the xHCI address rename found one stale local identifier, `command`; it was corrected and the isolated kernel build passed on retry. No unresolved M2 memory-safety or DMA-lifetime issue remains in the tested paths. QEMU results are emulator-only. No physical GPU, physical disk, passthrough device, or physical display mode was used.

## M4 — backend lifecycle and allocation safety

The VirtIO-GPU backend now tracks explicit discovery, validation, acquisition, initialization, active, failure, quiescing, reset, stopped, and quarantined states. New submissions are accepted only while active; teardown commands are permitted only during active quiescence. Command completion remains separate from scanout, buffer release, and DMA quiescence. Queue memory is released only after device reset is observed and PCI bus mastering is read back disabled. If reset or bus-master disable cannot be proven, potentially device-visible allocations are quarantined and remain pinned. The lifecycle is internal to the test-only backend and does not change Display ABI v1 or enable a production GPU backend.

`tests/VirtioGpuDriverHost.ps1` compiles and exercises the production VirtIO-GPU driver, protocol code, PMM, and DMA code against a host register/queue model. It passed staged queue-allocation failures at 0, 1, and 34 available frames; a fragmented PMM case with isolated single free pages but no 33-page command-buffer run; normal submit and backend resource teardown with exact PMM/DMA recovery; and a reset-timeout case that retained all 35 control-DMA pages as pinned/quarantined while bus mastering remained enabled. An attempted free of a quarantined queue page did not increase the PMM free count. This verifies backend resource teardown, not Display Core process teardown. `scripts/Build.ps1 -BootCheckpoint 0` passed, confirming the production build excludes the host-only register hooks. `git diff --check` passed.

During host-harness bring-up, one test run faulted because the fake notify pointer was present in the test cache but not the mapped PCI capability entry consumed by production queue setup. The fixture was corrected to populate that mapping; the complete driver host suite then passed. No physical GPU or PCI device was accessed.

An independent read-only M4 fault-path review found no reset-timeout or partial queue-allocation cleanup blocker. It also confirmed that M4 did not yet inject late/invalid backing completions or route teardown through Display Core process cleanup; those cases are covered by M5. The fragmentation case is exercised directly through the host PMM and production queue allocator.

## M5 — teardown, stale completions, and uncertain DMA

The deterministic host harness now compiles the production VirtIO-GPU driver, protocol, PMM, DMA code, and Display Core together. The scenarios enter through Display Core mode/session/buffer/copy/present APIs and use its process cleanup and reap paths. Each fault scenario runs in a fresh Python process to start with clean driver, PMM, and DMA state. These are software fault-model results; they do not establish device behavior, bus-master quiescence, or IOMMU isolation on physical hardware.

The suite passed normal process teardown and five injected failures: a held attach completion delivered after the caller timed out; a bad fence; an invalid used-ring ID; duplicate used-ring completion; and process exit while attach was outstanding. Checks assert the expected uncertain Display Core result, stale completion rejection, unchanged PMM free count after late/duplicate completion, pinned and quarantined ownership counts, and no reclamation after attempted frees. Reset timeout then leaves the queue published, PCI bus mastering enabled, and all 39 control/backing pages pinned and quarantined. A duplicate late queue entry after failed reap also leaves command count and allocation accounting unchanged. It is written into retained quarantined memory; the failed backend has no active completion poll path, so the test does not claim an active driver consumes or rejects that duplicate. The free probes exercise PMM's deferred-free behavior on pinned pages; final pin and free-count checks verify those pages remain retained during the failed-reap path. Normal teardown resets the backend, disables bus mastering, releases all control/backing pages, and returns the PMM to its exact baseline.

M5 verification actually run:

- `tests/VirtioGpuDriverHost.ps1` — PASS for M4 allocation rollback at 0/1/34 free frames, fragmented command allocation, normal backend teardown, reset-timeout quarantine, and all six Display Core process scenarios above.
- `tests/DisplayHost.ps1`, `tests/DmaHost.ps1`, and `tests/VirtioGpuProtocolHost.ps1` — PASS.
- `scripts/Build.ps1 -BootCheckpoint 0` — PASS with production warning-as-error kernel build, excluding host-only hooks.
- `git diff --check` — PASS; Git emitted only line-ending normalization warnings for newly added host harness changes.

During harness bring-up, the first combined link lacked host-only scheduler/interrupt stubs; these were added to the harness. A 4 MiB fixture could not retain the production 8 MiB PMM reserve while running Display Core, so the fixture was increased to 9 MiB and the suite passed. A separate experimental 16 MiB fixture process terminated with an access violation before producing an assertion; it was discarded and is not treated as product evidence. The final 9 MiB fixture passes all scenarios. No hardware or production code change was made to work around these harness issues.

The fault model confirms the tested code does not prematurely release uncertain DMA pages. Without verified device reset and PCI bus-master disable, Display Core reap deliberately fails and backing, ring, command, and response pages remain quarantined for the rest of the boot. There is no recovery/reuse mechanism for these quarantined pages. No verified IOMMU is present, and this host model cannot prove real hardware has stopped accessing memory. Those are explicit limitations, not successful isolation claims.

An independent read-only M5 delta review found no current-code safety blocker. It confirmed that the duplicate Display Core completion uses the original identifiers and sequence and is rejected as stale. It also called out the bounded coverage above: duplicate late used-ring memory writes are checked after quarantine, not consumed by an active driver, and the host model does not establish real-device behavior.

## M6 — final verification and release boundary

The isolated `tests/Phase9G2Qemu.ps1` rerun passed BIOS and UEFI QEMU TCG boot, two-buffer replacement, resource teardown, and checkerboard screenshot checks. QEMU used only the isolated `build/virtio-gpu-test/seyrix-virtio-gpu-test.iso`. The canonical `build/seyrix.iso` was 5,509,120 bytes with SHA-256 `5D44927982DAD5DFD9F76B1A6E16AC250CC2D89C4BC10708BEAE745EDF8281CA` before and after the GPU test build, and retained the same size and hash after the production build/link audits. The separate GPU test ISO hash was `76FC7B51F41A8D072BF4EE312E8640170D8D4B672B1186B17069DD0806FF9F7A`.

The following host suites were rerun for M6 and passed: `tests/Pci.ps1`, `tests/AhciHost.ps1`, `tests/NvmeHost.ps1`, `tests/VirtioHost.ps1`, `tests/UsbTopology.ps1`, `tests/DisplayHost.ps1`, `tests/DmaHost.ps1`, `tests/VirtioGpuProtocolHost.ps1`, `tests/VirtioGpuDriverHost.ps1`, `tests/Phase8FHost.ps1`, and `tests/Phase9EHost.ps1`. These cover passive PCI discovery's zero configuration writes and BAR/mapping safety; storage and USB ownership/timeout/quarantine behavior; Display ABI v1/v2 separation and quota accounting; DMA pinning and quarantine; VirtIO-GPU protocol/lifecycle and process teardown; and existing graphics/Aero host behavior. They are host models and do not constitute physical-device tests.

`tests/Phase6B2.ps1 -RuntimeOnly` exited successfully after rerunning the ECAM/legacy PCI RAM matrix, USB-only QEMU interrupt scenarios, and final production audits. The results were:

| PCI backend / firmware | RAM | PMM free pages baseline/final | Result |
| --- | ---: | ---: | --- |
| ECAM BIOS | 64 MiB | `14282/14280` | PASS |
| ECAM BIOS | 128 MiB | `30632/30630` | PASS |
| ECAM BIOS | 256 MiB | `63331/63329` | PASS |
| ECAM UEFI | 64 MiB | — | Unsupported before Seyrix startup: Limine high-memory allocation exhaustion |
| ECAM UEFI | 128 MiB | `18588/18586` | PASS |
| ECAM UEFI | 256 MiB | `51287/51285` | PASS |
| Legacy BIOS | 64 MiB | `14284/14282` | PASS |
| Legacy BIOS | 128 MiB | `30634/30632` | PASS |
| Legacy BIOS | 256 MiB | `63333/63331` | PASS |
| Legacy UEFI | 64 MiB | — | Unsupported before Seyrix startup: Limine high-memory allocation exhaustion |
| Legacy UEFI | 128 MiB | `18590/18588` | PASS |
| Legacy UEFI | 256 MiB | `51289/51287` | PASS |

Each successful matrix case returned exactly two architecture page-table frames. The script also passed USB-only `Both` dual-controller, MSI, and INTx Ring3 QEMU scenarios at 128 MiB with exact PMM recovery for both PCI backends. Its final standard production build passed `tests/Inspect-Elf.ps1` (static x86-64 ELF and four non-W+X load segments), `tests/Inspect-Initramfs.ps1` (all 13 records and exact ELF bytes), and canonical BIOS/UEFI El Torito ISO validation. A separate `scripts/Build.ps1 -BootCheckpoint 0` run after M5 also passed. M6's only unsupported matrix entries were the two UEFI 64 MiB pre-kernel Limine failures; they are not Seyrix passes. No M6 host, QEMU, build, or audit suite failed.

The initial pre-implementation Phase 9G.2 verification and M1–M5 milestone runs are recorded above. Harness bring-up failures and their corrections are also recorded in their milestone sections; none are reported as passing product behavior. The isolated QEMU checks ran with TCG. No physical GPU initialization, physical PCI configuration write, physical disk access, PCI passthrough, physical display mode change, or physical GPU backend was performed or enabled. The canonical production ISO was not replaced by the GPU test build. No GitHub push was made.

## Final limitations and remaining risks

- No verified IOMMU implementation exists. Current identity device-visible addresses do not isolate device DMA. The implementation enforces recorded ownership, pinning, and fail-closed quarantine, but cannot prove a physical device has ceased DMA after an uncertain reset or bus-master transition.
- On uncertain reset or bus-master status, resources are intentionally retained and pinned for the rest of the boot. This can permanently consume memory; there is no recovery or reuse path for such quarantined pages.
- VirtIO-GPU behavior is validated only in host fault models and QEMU TCG. No physical GPU driver/backend is enabled, and QEMU evidence does not establish physical hardware compatibility.
- A duplicate late used-ring write is modeled against already quarantined memory after backend failure; there is no active queue-consumer path in that failed state, and the test does not model a real device interrupt or prove real hardware stopped accessing the page.
- PCI ignored-write fault injection directly covers an ambiguous 32-bit MMIO sizing result. The independent review found no code blocker, but equivalent ignored-write fault cases for I/O and 64-bit BARs would improve branch coverage. Passive discovery itself is tested for zero config writes, and active sizing never derives a size from an assigned base.
- UEFI with 64 MiB RAM is unsupported at the pre-kernel Limine allocation layer for both PCI configurations. The kernel-level matrix passes BIOS 64 MiB and UEFI 128/256 MiB.
- The v2 quotas are hard ceilings, not allocation guarantees. At 64 MiB BIOS, the measured post-reserve bound is 47.781 MiB, insufficient for three 4K buffers. Allocation availability depends on firmware, runtime allocations, and PMM reserve preservation.

M0–M6 are complete. Phase 9G.5, Aero/VirtIO-GPU integration, and any physical GPU backend remain out of scope.
