# Seyrix — Phase 9G.0: Native Display Subsystem Investigation & Architecture

**Date:** 2026-10-22
**Status:** Investigation and architecture complete. No display implementation or graphics-path changes were made.
**Source revision inspected and used for the ISO:** a2e9a56a8d634ce7dc2029eeb2a8410a4a9b475f
**Recommendation:** Start with QEMU virtio-gpu-pci using the documented 2D protocol.

No physical GPU MMIO/configuration writes, native initialization, display-mode changes, or controller-ownership handoff were attempted.

## 1. Executive summary

The physical tearing cause reported in Phase 9F.4 is confirmed by the current source: Aero completes composition in private memory, then GFX_PRESENT copies those pixels to the one active Limine framebuffer. The user-confirmed physical result is that horizontal tearing persisted after Phase 9F.4. The kernel serializes its own writers and orders CPU stores, but it has no display-vblank signal or scanout page switch. A copy can therefore overlap the monitor's scanout. Damage batching improves CPU work and responsiveness; it cannot make the framebuffer write tear-free.

Seyrix already has useful foundations for a later driver: Limine framebuffer discovery and validated mapping, PCI enumeration and interrupt routing, physical page allocation, x86 page mapping, DMA allocation/quarantine, and responsive Aero damage composition. It does not have a display-device model, connector or mode enumeration, a display driver, a GPU memory manager, IOMMU isolation, or a presentation-completion API. Existing PCI enumeration reads device identity and BAR base/type information, but does not report detailed hardware capabilities or safely determine BAR sizes without a configuration-space write.

The proposed direction is a kernel Display Manager with per-device drivers, separate output/mode/session/buffer objects, capability negotiation, opaque handles, bounded accounting, and distinct submission, scanout, and buffer-release events. Aero remains responsible for composition and frame pacing. Applications continue to render into private memory and communicate with Aero over IPC. The existing GFX_* ABI and Limine framebuffer path remain available as the fallback; Phase 9G.0 changes neither.

The first driver should be a documented QEMU VirtIO-GPU 2D backend. It can validate device enumeration, resource/buffer ownership, command submission, scanout selection, event/error handling, and multi-output object design in a controlled emulator. VirtIO's command fences and scanout commands do not establish physical-monitor vblank timing. A passing QEMU test must not be presented as proof of physical tear-free output.

**Evidence labels used below:** “Verified” describes repository code, existing reports, or a cited specification. “Proposal” describes the recommended design. “Unresolved” identifies work that needs an implementation experiment, more hardware evidence, or an explicit physical test.

## 2. Current graphics pipeline

### Verified source path

~~~mermaid
flowchart LR
  A[Application private pixels] -->|bounded pixel messages| B[Private IPC channel]
  B --> C[Aero validates message and stores per-client pixels]
  C --> D[Aero damage map and compositor]
  D -->|composes 256x128 tiles or adjacent 512x128 batches| E[Aero user-space presentation surface]
  E -->|GFX_PRESENT + surface handle| F[Kernel checks global graphics lease and handle]
  F --> G[usercopy_from into kernel staging buffer]
  G --> H[Framebuffer writer lock, clip and pixel-format conversion]
  H --> I[Direct stores to active Limine framebuffer aperture]
  I --> J[Display controller scans out the same active buffer]
~~~

1. The Limine response can contain multiple framebuffer descriptors. framebuffer_early checks the response and memory map, validates the first supported framebuffer layout, and records its address, dimensions, pitch, bpp, and RGB masks. It deliberately copies only the descriptor prefix and does not parse a firmware mode list. The framebuffer pages are checked against the reserved memory map, mapped with the existing device-page mapping, then used by the kernel console.
2. The current syscall family is SEYRIX_SYS_GRAPHICS (22). GFX_QUERY returns the Limine-backed display dimensions/format; GFX_ACQUIRE requires the process graphics capability and obtains Seyrix's single global graphics-owner PID/token. It enters graphics mode, suppressing console writes to the screen while the lease is held. GFX_CREATE/GFX_CREATE_FRAME create bounded user-backed surfaces, GFX_PRESENT submits them, and GFX_DESTROY/GFX_RELEASE tear down surface/lease state. GFX_EVENT/GFX_WAIT/GFX_WAIT_ANY report input/readiness; diagnostics operations expose counters only. The existing ABI is in kernel/include/seyrix/graphics_abi.h; syscall handling and surface/lease checks are in kernel/drivers/graphics.c.
3. A process creates a bounded XRGB8888 surface. The kernel stores its dimensions, stride, format, and user address. On each GFX_PRESENT, it validates the request and copies the submitted surface through usercopy_from into fixed kernel staging memory; the original user pointer is not passed to a device.
4. framebuffer_graphics_present serializes writes with the console lock, clips the region to the screen, converts XRGB8888 to the boot framebuffer's masks when required, and writes directly to the active framebuffer address using the firmware-supplied pitch. An sfence orders stores; it does not wait for a display refresh or switch scanout buffers. Releasing the lease clears and repaints the kernel console.
5. Aero's aerocomp process holds the graphics lease. Apps send pixel updates over per-client IPC channels. Aero validates message versions, client/window identity, generation and pixel spans before updating its per-client RAM. It composes damage regions in user memory and submits them through GFX_PRESENT. Window movement damages old and new bounds; resize-frame transactions are committed after full pixel coverage. Input dispatch can occur between bounded damage presentations.

The Phase 9F.4 report records the same pipeline and explicitly says the last framebuffer copy may overlap scanout. The later physical USB-image report verified boot and Aero interactions in QEMU but states that manual physical tearing verification remains outstanding. These reports are retained, with contents unchanged, as [Phase 9F.3](phase9f3-2026-10-21.md), [Phase 9F.4](phase9f4-2026-10-21.md), and [Phase 9F.4 physical image verification](phase9f4-physical-image-2026-10-22.md).

## 3. Physical tearing root-cause analysis

**Verified:** The display engine continuously reads a front buffer to emit rows to the monitor. Seyrix writes changed rows into that same memory while Aero is presenting. The write may occur before, during, or after the scanout reaches a given row. The monitor can consequently show portions from different completed frames in one refresh.

The staging copy makes the submitted region internally complete before the final framebuffer write. The lock prevents the kernel console and graphics presenter from interleaving their stores. Clipping, pixel conversion, batching, sfence, and timing metrics do not make the final copy atomic with respect to scanout. They do not create a second scanout buffer or a vblank boundary. This is why the Phase 9F.4 performance work could preserve responsiveness and reduce redundant work while leaving physical tearing possible.

**Required distinction:** A RAM backbuffer followed by a CPU copy into the active Limine framebuffer still writes the active scanout target. It is not a synchronized presentation path and must not be described as tear-free. A true tear-free path requires driver-supported scanout buffers plus a supported activation boundary, normally hardware page flipping at vblank, and completion semantics that say when the old buffer is safe to reuse.

## 4. Available PCI and graphics infrastructure

### PCI and device discovery

**Verified:** pci_enumerate walks segment/bus/device/function topology using ACPI PCI roots, MCFG ECAM ranges, and PCI bridges. Its callback receives BDF, vendor/device IDs, class/subclass/programming interface, header type, BAR base/type/prefetch flags, and conventional MSI/MSI-X capability offsets. The current boot diagnostic prints the segment, bus, device/function and config backend; it does not print the IDs, class code, BARs, display-controller identity, or connector topology. No display-class driver or GPU-specific inventory is present.

The ordinary enumeration path reads BAR base/type fields and does not determine BAR sizes. pci_get_bar/pci_mmio_bar determine size by temporarily disabling PCI decoding, writing all ones into BAR configuration registers, reading the mask, and restoring the original values. This Phase 9G.0 review did not invoke those functions on physical hardware. A future “read-only probe” must not call them; safe resource sizing/ownership must be designed before driver initialization.

The developer PC's Windows PnP display inventory was queried read-only and returned one active display adapter: NVIDIA GeForce RTX 5070 Ti, PCI vendor/device 10DE:2C05. No Intel display adapter appeared in that inventory. This is host OS evidence, not a Seyrix boot log, and it does not identify which controller owns the Limine framebuffer or whether an unreported/disabled iGPU exists.

### ACPI, memory, interrupts and DMA

- ACPI discovery currently parses root PCI buses, MCFG ECAM, MADT IOAPIC/IRQ routing, and selected power tables. It has no connector, monitor, or display-mode topology.
- Existing PCI config access, BAR mapping, MSI/MSI-X and INTx routing, IRQ-vector ownership, and APIC/IOAPIC facilities can support later drivers. Display-specific interrupt meanings and flip/vblank dispatch still need driver code. Interrupt callbacks must remain bounded and defer buffer/session notifications out of hard-interrupt context.
- PMM/VMM support physical-page allocation, HHDM kernel mapping, mapping/unmapping, and device mappings using an existing UC PAT slot. These APIs are useful for kernel-owned buffers and MMIO, but do not provide revocable, per-process GPU-buffer mappings.
- dma_alloc_pages_below allocates zeroed, contiguous, kernel-only HHDM pages, with a current limit of 256 pages per allocation. Failed-to-quiesce DMA regions can be quarantined rather than freed. There is no IOMMU/DMA-remapping subsystem in the inspected kernel source. These primitives are useful for small device queues but are not a complete GPU memory manager or a multi-megabyte scanout-buffer API.
- A VirtIO block driver exists, but it is block-specific. No generic VirtIO transport/display resource layer or VirtIO-GPU driver is present.

### Limine framebuffer and current graphics interfaces

The Limine framebuffer backend is the only display path. It validates the firmware aperture against reserved memory-map entries, keeps a mapped aperture, and exposes the pixel metadata described above. It reports no vblank, page-flip, scanout activation, hotplug, monitor mode list, or hardware synchronization operation. GFX_* is a lease-and-surface API for one compositor owner and one linear framebuffer, not a general display device API.

**Reuse candidates:** PCI topology and interrupt services; validated VMM device mapping; DMA allocation/quarantine after its limitations are addressed; framebuffer format/stride handling; kernel console; Aero's IPC validation, compositor, damage tracking, resize transactions, and graphics input queue.
**Abstraction needed:** PCI resources/driver binding; display device/output/mode objects; display sessions; kernel-owned scanout buffers; buffer/fence lifecycle; capability negotiation; typed errors and hotplug; per-output frame queues and completion; safe framebuffer/native-driver ownership arbitration. Aero's rendering code can remain, but its presentation backend must eventually negotiate the new API.

## 5. Candidate GPU-driver comparison

| Candidate | Verified capabilities and documentation | Main engineering cost / limit | Assessment |
|---|---|---|---|
| **QEMU VirtIO-GPU PCI, 2D** | OASIS VirtIO 1.4 defines display-info/EDID queries, 2D resources, attached guest-memory backing, transfer-to-host, flush, scanout assignment, command fences, up to 16 protocol scanouts, and an example with multiple resources switched using SET_SCANOUT. QEMU documents a default 2D backend. | New VirtIO-GPU queues/protocol, PCI binding, resource tracking and device-reset handling are required. The display-info response supplies enabled state and output rectangle; refresh/timing details depend on EDID or the device and are not a guaranteed vblank interface. A command fence is not a physical vblank signal. QEMU's configured output count still needs to be verified. | **Recommended first.** A public, versioned protocol and repeatable emulator make it the safest place to validate display-core lifecycles. It cannot prove physical monitor tear-free output. |
| **QEMU Standard VGA / Bochs VBE** | QEMU documents PCI ID 1234:1111, a default 16 MiB framebuffer BAR, a 4 KiB MMIO BAR, and the Bochs display interface. | Closest to a framebuffer aperture; not a good test of a general resource/queue API. Its documented interface does not define a modern vblank-driven page-flip completion contract. Mode-setting writes would still need to be treated as device ownership. | Useful as a fallback/compatibility comparison and a small virtual register-mapping exercise; weaker validation of the proposed native presentation model. |
| **Intel integrated graphics** | Linux i915 and xe kernel documentation and source describe integrated display/render blocks, buffer management, firmware and display responsibilities. Xe documents the shared Intel Display Driver/KMS layer. | The available PC inventory returned no Intel display adapter. iGPU generation, board routing, firmware state, power domains, display microcontroller/firmware, memory management and vblank behavior must be confirmed on a specific machine. Driver scope is substantial. | Reconsider if suitable Intel test hardware with generation-specific documentation becomes available. No current verified target. |
| **AMD graphics** | Linux AMDGPU Display Core documentation describes the display pipeline, modesetting, interrupts, vblank and page-flip completion; display hardware varies by DCN/DCE generation. | No AMD test hardware was identified. Initialization, firmware, display-generation differences, interrupts, memory and connector routing make this too broad until a specific card and board are selected. | Strong long-term public architectural reference; no current verified implementation target. |
| **NVIDIA, including RTX 5070 Ti** | Windows PnP confirms host PCI ID 10DE:2C05; NVIDIA's open kernel-module repository lists GeForce RTX 5070 Ti (2C05). NVIDIA's repository requires modules to match corresponding GSP firmware and user-space driver components. | Open modules are part of NVIDIA's Linux stack, not a standalone, documented register programming guide. GSP firmware, driver/userspace coupling, ownership and recovery add complexity. A locally listed PCI ID does not establish a safe independent Seyrix initialization sequence. | Keep as a later candidate after protocol/core validation and a specific physical feasibility review. Do not start with undocumented register programming. |

Sources: [OASIS VirtIO 1.4 specification](https://docs.oasis-open.org/virtio/virtio/v1.4/cs01/virtio-v1.4-cs01.pdf), [QEMU VirtIO-GPU documentation](https://www.qemu.org/docs/master/system/devices/virtio/virtio-gpu.html), [QEMU Standard VGA specification](https://www.qemu.org/docs/master/specs/standard-vga.html), [Intel i915 documentation](https://docs.kernel.org/gpu/i915.html), [Intel xe documentation](https://docs.kernel.org/gpu/xe/), [AMD Display Core documentation](https://docs.kernel.org/gpu/amdgpu/display/index.html), and [NVIDIA open GPU kernel modules and supported device list](https://github.com/NVIDIA/open-gpu-kernel-modules). The OASIS specification says a VirtIO GPU fence response is sent after command processing is complete; that is not a vblank guarantee. These are design references, not evidence that Seyrix currently supports any listed GPU.

## 6. Proposed display subsystem architecture

**Proposal:** Add a hardware-independent kernel Display Manager (DM) between Aero and backend drivers. It owns stable opaque object IDs, output ownership, buffer accounting, capability normalization, request validation, event delivery and failure cleanup. A driver owns device-specific discovery, mode validation, mappings/queues, scanout programming and hardware completion reporting. The DM must not pretend that a driver capability exists when the backend does not provide it.

~~~mermaid
flowchart TB
  Apps[Applications: private surfaces] -->|existing private IPC| Aero[Aero compositor and frame scheduler]
  Aero -->|typed display session API| Core[Kernel Display Manager core]
  Core --> Policy[Capabilities, sessions, output/mode objects, buffers, events]
  Policy --> Virtio[QEMU VirtIO-GPU driver]
  Policy --> Physical[Future documented physical GPU driver]
  Policy --> Limine[Limine framebuffer fallback provider]
  Virtio --> Device[Device scanouts and output events]
  Physical --> Device
  Limine --> FB[Existing single unsynchronized framebuffer]
  Device --> Monitors[One or more monitor outputs]
  Core -->|completion, release and error events| Aero
  Legacy[GFX_* compatibility path] -->|exclusive output lease| Limine
~~~

The diagram shows future layers only. In Phase 9G.0, all existing callers still use the current GFX_* implementation and Limine framebuffer backend.

### Objects and driver capabilities

- **Display device:** PCI/transport identity, driver instance, lifecycle state, driver capability set, and zero or more outputs/pipelines.
- **Output/connector:** opaque ID, device ID, connection state, physical/virtual connector type when known, mode generation, active mode, and supported mode list. Driver may return “unknown” for physical connector type.
- **Mode:** dimensions, refresh rate as a rational/millihertz value when known, pixel clock/timing fields only when supplied by the driver, flags (interlaced, preferred, variable refresh, etc.), and a generation-bound opaque mode ID. Do not infer a refresh rate from width/height.
- **Session:** owner process, permission/capability, output set, event queue, buffer quota, and monotonically increasing request IDs. Initially, only the trusted Aero compositor (or a controlled kernel test client) receives display-session authority.
- **Buffer:** opaque ID, owner session, dimensions, format, stride, byte size, generation, backend storage, and state. Do not expose physical addresses, GPU virtual addresses, BAR mappings, or device queues to applications.
- **Presentation:** request ID, output and mode generations, buffer ID, optional damage list, sync target/flags, and result/event sequence.

Driver capability negotiation is per device and output. At minimum it should report supported formats and stride alignments, maximum dimensions/bytes, number of outputs and buffers, CPU-copy/import support, damage-rectangle support, page-flip support, vblank-event support, presentation-completion meaning, buffer-release meaning, hotplug support, and whether refresh/timestamps are known. Page flip, vblank notification, and safe old-buffer release are independent capabilities; do not collapse them into one vsync flag.

### Conceptual presentation operations

The user-facing ABI should be a versioned family of typed operations, not raw device commands:

1. Enumerate devices and outputs; query current output state and generation.
2. Query modes/capabilities; optionally validate a requested mode before committing it.
3. Acquire/release a session for one or more outputs using a kernel capability. Output ownership is exclusive while the session is active.
4. Allocate a compatible kernel-owned buffer, or submit a copied frame. A later import/map operation is allowed only when a secure revocable mapping and device-DMA policy exist.
5. Submit a completed frame, optionally with damage and a requested synchronization policy. Return an opaque submission ID or an immediate typed error.
6. Wait for/receive independent events: rejected, command complete, scanout activated, old buffer released, vblank/timestamp (when supported), output changed, or device error.
7. Release only an inactive buffer owned by the session; recover/reset a failed output through driver-defined operations.

Typed errors should distinguish at least invalid descriptor, inaccessible user range, stale output/mode generation, unsupported format/feature, busy output/queue, quota exhaustion, disconnected output, device I/O/reset, timeout, and unsupported recovery. A device reset or timeout is not by itself proof that DMA has stopped.

### Division of responsibility

- **Kernel DM core:** process authority; object generations; checked arithmetic; ownership; quotas; copy-in/copy-out; state transitions; events; default policy; driver capability reporting; legacy/fallback arbitration.
- **Kernel driver:** PCI matching and resource claim; device-specific protocol; DMA/interrupt/MMIO; connector/mode discovery; scanout buffer constraints; hardware ordering and completion semantics; reset/quiesce and uncertainty reporting.
- **Aero:** scene state, IPC and application isolation, composition, damage and resize transactions, frame pacing, and presentation policy chosen from advertised capabilities. Aero should not program GPU registers or issue arbitrary GPU commands.
- **Applications:** continue rendering privately and sending pixels to Aero. They do not enumerate or own physical displays by default and cannot map arbitrary GPU memory.

## 7. Buffer ownership and security model

### Initial copy-submit model

The first VirtIO backend should use copy-submit. Aero completes composition in its own user memory; a submit call provides dimensions/stride/format and a user source address. The kernel copies the full submitted bytes using a validated user-copy primitive into a DM-owned, bounded buffer before queueing device work. It does not retain the user pointer, accept a user-provided physical/GPU address, or let the device DMA directly from arbitrary application memory. A later zero-copy capability is deferred until revocable mapping, pin/unpin and DMA-isolation rules are implemented and tested.

For every input, validate ABI version and structure size, session/output/buffer ownership, mode generation, supported format, nonzero dimensions, stride lower bound/alignment, damage count/bounds, and all address/size arithmetic with checked 64-bit operations. Enforce a per-session and per-output byte budget, maximum buffer count, maximum dimensions, maximum queue depth, and global memory cap before allocating. Copy descriptors with usercopy_from and results/events with usercopy_to; never trust that a valid user pointer at allocation time remains valid later.

### State and reuse rules

~~~text
FREE -> WRITING -> READY -> QUEUED -> ACTIVE -> RETIRED -> FREE
                      \-> REJECTED/ERROR -> RELEASED (after cleanup is proven safe)
~~~

- **FREE / WRITING:** owned by one session; CPU writes or completes a copied submission.
- **READY:** rendering is complete and input validation/copy has finished. This says nothing about presentation.
- **QUEUED:** driver accepted the request. The caller must not mutate/reuse its source if the backend has not copied it; under the initial copy-submit model, the caller may reuse its original source when the synchronous kernel copy returns.
- **ACTIVE:** driver reports the buffer is selected for scanout. It remains owned by the driver/session and must not be overwritten or released.
- **RETIRED:** a later scanout activation has made the old buffer no longer readable by scanout; only then may the driver return a safe-release event and the core recycle it.
- **ERROR:** request or device failed. Complete the request with an error, wake waiters, and release only resources known to be detached and quiesced. If DMA/scanout state is uncertain, quarantine the backing pages and mark the output failed instead of reusing memory.

Session close and process exit revoke handles, cancel queued-but-not-accepted work, fail outstanding requests, and ask the driver to stop/replace scanout. A kernel timeout must not silently free an active or DMA-visible buffer. Generation-tagged IDs prevent stale descriptors from addressing a newly allocated object. Event queues are bounded; overflow must produce an explicit resync/overflow event rather than silently losing ownership transitions.

This model prevents one process from naming another session's buffer and prevents the compositor from reusing an active scanout buffer. Physical DMA isolation remains a prerequisite: until Seyrix has an IOMMU or equivalent device-visible memory protection, a physical bus-mastering GPU and its driver are trusted kernel components. The user API still must not expose device memory or general command submission.

## 8. Presentation synchronization design

### Four distinct milestones

1. **Rendering complete:** Aero has finished composing a coherent frame in private memory.
2. **Submission accepted:** the kernel copied/validated the frame and the driver accepted the command. The frame may still be in a queue.
3. **Scanout activation:** the display device selected this buffer for an output. A command-fence or host-processing event is not necessarily a vblank or visible-pixel event.
4. **Display completion:** the driver reports the hardware boundary it can actually observe, such as a vblank-latched flip or the end of a scanout interval if the device exposes that event. Most hardware does not report when a monitor has emitted every pixel or when the panel has visibly responded; the API must name the event semantics and must not claim photon-level completion.
5. **Buffer release:** separately, the driver confirms that scanout no longer reads the old buffer and the core may recycle it.

~~~mermaid
sequenceDiagram
  participant A as Aero
  participant K as Display Manager
  participant D as Display driver
  participant S as Scanout
  A->>K: submit complete frame (opaque session/buffer)
  K->>K: validate + copy + reserve bounded request
  K->>D: queue buffer and sync request
  D-->>K: command accepted/completed (capability-specific)
  D->>S: activate at supported boundary
  S-->>D: flip/vblank completion, if supported
  D-->>K: activation + prior-buffer-safe events
  K-->>A: ordered completion/release events
~~~

### Buffering, damage and frame pacing

- **Double buffering:** one active front buffer plus one complete back buffer. Compose/copy the complete next frame into the back buffer, then request hardware activation at a reported vblank. Two buffers usually minimize latency while avoiding writes to active scanout.
- **Triple buffering:** add one queued/renderable buffer when the compositor can produce faster than refresh or scheduling jitter makes a two-buffer pipeline stall. Cap the queue at one pending frame per output initially; more queued frames add latency. Older frames may be coalesced only while still READY and before any driver/hardware ownership transfer.
- **Damage:** damage tracking remains useful to reduce composition and upload work. It does not change the need to activate a complete coherent back buffer. The driver/core must preserve unchanged pixels in the next buffer (copy-forward) or Aero must compose a complete frame. Buffer age/history and multiple monitors need per-output accounting.
- **Vblank and fences:** expose VBlank counter/timestamp, requested target, flip completion, and buffer-release guarantees separately. Linux KMS documents that userspace waits for a page-flip completion event before recycling the old buffer; that is a useful lifecycle reference, not an ABI Seyrix must copy. VirtIO SET_SCANOUT/fence processing is useful for protocol tests but does not establish a physical monitor's refresh boundary.
- **Missed intervals:** report late/missed targets and present at the next valid boundary where supported. Keep input and IPC processing live while a frame waits. Do not insert fixed sleeps or claim synchronization from timer estimates. For variable-refresh/disabled outputs, report only guarantees the driver can actually make.
- **No synchronization support:** Aero negotiates the strongest safe supported mode and receives an explicit UNSYNCED/unsupported result. It may continue its existing immediate framebuffer fallback to preserve desktop usability and responsiveness, with the known possibility of tearing. No artificial delay is used as a substitute for hardware timing.

Linux KMS page-flip completion and old-buffer reuse semantics are documented at [Kernel Mode Setting (KMS)](https://docs.kernel.org/gpu/drm-kms.html). The OASIS VirtIO-GPU 2D operation describes creating multiple resources and switching scanout with SET_SCANOUT; its fence contract is command processing, not a physical vblank guarantee.

## 9. Multi-monitor architecture

Model outputs independently from PCI devices: one GPU can have several outputs/pipelines and a system may have multiple display devices. Each output has its own connector state, mode generation, active mode, format constraints, scanout queue, buffer pool, event sequence, vblank counter/timestamp and recovery state. A session may own a set of outputs, but ownership and failure are tracked per output.

Aero should build a logical desktop layout above those output objects. It may mirror one scene to multiple outputs or compose separate output rectangles, but must not assume equal dimensions or refresh rates. Output clocks can differ; pace each output against its own events. A frame spanning two outputs may complete at different times, and the API should make that observable instead of claiming an atomic cross-GPU swap. Hotplug or mode-generation change invalidates affected buffers and pending requests and requires a fresh mode query. VirtIO's protocol provides multiple scanout objects, but the actual count and mode/timing information remain driver capabilities.

## 10. Firmware framebuffer fallback and handoff

Keep the Limine framebuffer mapped and registered as the boot/recovery output. It remains the path for early boot diagnostics, unsupported devices, driver-init failures and the current GFX fallback. The new manager must not treat the framebuffer mapping as ownership of the display controller or promise firmware restoration after native modesetting.

**Proposed transition:**

~~~text
Limine framebuffer active
  -> discover candidate driver without writes
  -> prepare driver, queues, memory, outputs and complete first frame
  -> quiesce GFX/console writers and close the old output lease
  -> driver commit: exclusive native scanout ownership
  -> native output active
~~~

- Before commit, keep the current framebuffer/console live. Any allocation, capability, firmware, or mode validation failure aborts cleanly to the existing fallback.
- At commit, establish one writer for the output. Stop new GFX_PRESENT submissions, finish or cancel old submissions, serialize console writes, and switch ownership as a single documented state transition. There must never be a period when both the fallback path and native driver write the same output independently.
- Keep the firmware mapping and metadata until the native driver is stable and no code relies on them; do not unmap or free the firmware aperture as though it were a normal buffer. Once a native mode is active, the old aperture may no longer be displayed, and it must not be advertised as a visible recovery screen.
- Preserve serial diagnostics across handoff. While graphics ownership is active, current framebuffer console drawing is suppressed by graphics_mode; a future transition must account for that existing behavior and provide a panic/recovery output path that does not wait on normal compositor events.
- If initialization fails before native commit, return to the Limine backend. After commit, try restoration only if the driver documents a safe reversible sequence and the old mode/resources are still valid. Otherwise mark the output failed, preserve serial/recovery diagnostics, and do not claim that firmware scanout can be restored. Some hardware may remain blank or at its last mode after a native-driver failure.
- A driver timeout or crash does not prove scanout or DMA stopped. Keep active resources pinned/quarantined until the driver can establish quiescence or the system reboots.

## 11. Recommended first driver target

**Select QEMU virtio-gpu-pci with the documented 2D backend.** It is a protocol-defined virtual GPU/controller, has QEMU's repeatable device model, exposes resource create/attach/transfer/flush/scanout operations, and can exercise multiple outputs and buffer lifecycle with no physical GPU writes. Start with copy-submit and kernel-owned backing, without virgl/3D, host blobs, user GPU command buffers, or user mapping of device memory.

This target can prove that Seyrix enumerates a virtual display, validates outputs and formats, allocates/retires buffers safely, transfers complete frames, handles command completion/errors, and routes events through the DM. It may test that multiple resources can be selected for scanout. The protocol does not provide a standard physical-vblank completion guarantee, and QEMU's host display surface is not a physical panel driven by Seyrix. Passing QEMU therefore cannot establish that a hardware scanout changes only at a monitor's refresh boundary, nor that the RTX 5070 Ti or another physical GPU is supported.

The first QEMU milestone should explicitly report PAGE_FLIP_COMMAND if SET_SCANOUT is supported and VSYNC_EVENT=unavailable unless the implemented QEMU transport/backend demonstrably supplies a separate synchronization event. Do not call the VirtIO command fence a vblank fence.

## 12. Incremental implementation roadmap

| Phase | Scope | Acceptance criteria |
|---|---|---|
| **9G.1 — Display Core** | Add versioned display objects, driver/capability contracts, outputs/modes, sessions, opaque IDs/generations, quotas, copy-submit, buffer-state machine and event/error API. Keep GFX_* behavior and fallback available; no physical GPU implementation. | Host tests cover enumeration limits, invalid/stale IDs, mode generations, user-copy faults, checked arithmetic/stride, ownership isolation, exclusive output leases, quota exhaustion, bounded queues, process exit, error unwind, active-buffer nonreuse and no leaks. Existing graphics/Aero suites continue passing. |
| **9G.2 — Virtual Display Driver** | Implement VirtIO-GPU PCI 2D only, against the selected OASIS protocol version. Add QEMU configuration and a controlled test client. | BIOS/UEFI QEMU boots with no physical disks. Verify display-info/EDID handling, supported format/stride, resource create/attach/transfer/flush/scanout, two-buffer replacement, completion/error and teardown. Inject malformed/failed requests and reset/disconnect where QEMU supports it. Confirm old-buffer release only after a proven backend transition. Screenshots/checkerboards verify content. Report vblank unavailable unless observed through an explicit protocol contract. Do not claim physical tearing results. |
| **9G.3 — Physical Driver Feasibility** | Select one exact documented GPU and test system. Compare public programming guides, mature driver sources, required firmware, PCI functions, connectors, mode validation, memory/DMA reachability, IRQ and vblank/flip events. | A written feasibility gate identifies exact PCI ID/revision, board/firmware/connector setup, firmware binaries and licensing/dependencies, required safe mode, memory constraints, interrupt flow, recovery procedure and test hardware. Read-only inventory may use safe OS interfaces; physical GPU register writes or controller takeover wait for the explicit test gate. If no supportable path exists, defer the target rather than guess register sequences. |
| **9G.4 — Native Physical Display Driver** | Controlled, reversible implementation of one selected driver: first read-only identification and resource planning, then mapping and firmware-preserving initialization, then one output/mode, buffers, flip/vblank and cleanup. A small test presenter precedes Aero integration. | Explicit physical-test authorization is recorded. Each step has serial logs, known-good fallback media, a documented rollback, output/mode and buffer-lifetime checks, repeated flip tests with visible tear test patterns, vblank/flip counters, driver-error handling and reboot recovery. No write to physical GPU registers before this gate. |
| **9G.5 — Aero Integration** | Add an Aero presentation backend that negotiates the new API and synchronized features, with existing GFX/Limine fallback when unsupported. Preserve application IPC, window movement/resizing, input interleaving and cleanup. | QEMU and authorized physical runs verify correct full-frame content, damage history, new/old window bounds, resize transactions, no reuse while active, frame pacing, input latency, completion under load and fallback behavior. Tearing may be called eliminated only after physical testing on the selected monitor and driver. No fixed timing delays. |
| **9G.6 — Multi-Monitor and Recovery** | Independent output modes/queues, hotplug, mirroring/extended layout, mixed refresh rates, session teardown and native-driver recovery. | Test one and multiple outputs, independent mode changes, connect/disconnect, different refresh rates, one-output failure, stale generations, compositor restart, driver reset and fallback. Check per-output buffer accounting and ensure one failed output does not leak or strand another. Document unsupported cross-output atomicity. |

These phases are conditional on source and hardware evidence. A capability absent from the selected device remains unsupported; later stages do not assume it exists.

## 13. Test strategy and verification performed

### Phase 9G.0 verification

| Check | Result | Evidence / limitation |
|---|---|---|
| Source revision | PASS | Inspected HEAD a2e9a56a8d634ce7dc2029eeb2a8410a4a9b475f. No kernel, userland, test, or build-script source was changed. |
| Canonical ISO rebuild | PASS | scripts/Build-Phase9A.ps1 -LogLevel Info; output build/seyrix.iso; BIOS and UEFI El Torito entries validated. ISO SHA-256: 98b4a4242573ee71a4affadcae4702b876e62a4032d85bcc029d75351f8c275e. Build identity: b2ee8fd7b7a5d7ac382d18793647a083adc9e02aafe9d86fcfc24a10957fc8bc. The ISO was built from the inspected source revision before this documentation-only commit. |
| Graphics host tests | PASS, 6/6 | Existing host fixture functions: graphics syscall, HID, pixels/formats, latency, wait-any and wait-any-set. Fixture and invocation evidence are under build/verification/phase9g0-readonly-host/. |
| Aero production-core host tests | PASS, 16/16 | Existing bounds, update, composition, drag, resize, controls, resize protocol, lifecycle, repeat, remove, damage, damage-composition, three-window stack, initial visibility/RLE, initial-frame coverage and resize-frame transaction cases. |
| Phase 9F.4 QEMU drag regression | PASS | tests/phase9f4_drag_qemu.py against the rebuilt ISO, QEMU TCG, q35, BIOS, 128 MiB, one vCPU, -display none, USB keyboard/mouse, no physical disks. Window reached (600,360); unchanged window pixel match 1.0; old area differing pixels 0; queue drops 0; graphics/IPC/render-memory/compositor cleanup passed. Evidence: build/verification/phase9g0-drag-tcg/drag-tcg-result.json and screenshots. The run exercises the current Limine framebuffer software path, not VirtIO-GPU and not physical panel scanout. |
| Read-only host display inventory | PASS | Windows PnP listed NVIDIA GeForce RTX 5070 Ti, 10DE:2C05; this did not access GPU registers and is not Seyrix runtime evidence. |
| Physical GPU activity | NONE | No physical GPU register writes, modesetting, or controller takeover occurred. |
| git diff --check | PASS | Run after report and historical-path changes; see final commit state. |

One initial QEMU script invocation omitted its required QEMU executable argument and returned its usage line (exit 1 before launching QEMU). The corrected invocation above passed. No graphics/Aero test failed in this Phase 9G.0 verification. The full prior BIOS/UEFI desktop matrix was not rerun. The Phase 9F.4 report records an earlier Windows Phase 9E wrapper failure; the subsequent physical USB-image report documents a host-fixture repair and passing standalone host reruns.

### Required tests for later phases

- **Unit/host:** checked arithmetic boundaries; hostile descriptors; faults across unmapped pages; output/session isolation; stale handles; buffer-state transitions; quota limits; duplicate/out-of-order events; session death; failed submission and reset cleanup; no freeing active or uncertain DMA resources.
- **QEMU:** BIOS and UEFI, TCG first, bounded RAM/CPU, serial logs, no physical disks; content screenshots, format/stride and mode changes, multiple output IDs, display resize/hotplug/reset when supported, queue saturation, malformed command responses, output teardown and fallback. No physical tear-free claims from these tests.
- **Physical:** only after the explicit 9G.4 authorization gate. Record exact GPU PCI ID/revision, driver/firmware, monitor/cable, mode and refresh. Exercise full-screen high-contrast horizontal patterns and rapid window drags on each supported mode, repeated page flips under load, reconnect/reboot, and driver failure/recovery. Confirm flip/vblank counters against visible output; preserve a known-good boot path. A physical camera test may supplement but does not replace display-controller completion evidence.

## 14. Risks and unresolved questions

1. **VirtIO synchronization:** The standard commands support resource transfer, flush and scanout selection, but no standard physical vblank event was identified. Whether a particular QEMU presentation frontend exposes additional timing must be tested separately and cannot be generalized to hardware.
2. **Firmware handoff:** The Limine response does not identify display-controller ownership or describe a reversible native handoff. A native driver may not be able to restore firmware scanout after modesetting.
3. **DMA isolation:** There is no IOMMU in the inspected kernel. Until one is implemented or device-specific constraints are proven sufficient, a physical GPU driver is privileged and its bus mastering can potentially reach memory outside intended buffers.
4. **Memory mapping lifetime:** Current user-copy checks are suitable for immediate copy-submit, but a mapped-buffer API needs pinning, permissions, revocation, process-exit cleanup, device address translation and cache coherency rules.
5. **PCI resource safety:** The existing BAR sizing helper writes PCI configuration state. Add a resource ownership/probing model before a physical driver can claim/map resources; do not treat current enumeration as a complete read-only diagnostic interface.
6. **Interrupt and completion meaning:** A device interrupt may report command processing, vblank, scanout activation or prior-buffer release. A driver must document which event it has measured and avoid signaling “presented” from a generic command completion.
7. **Refresh and EDID:** Some virtual/physical devices may report only dimensions or incomplete monitor data. Refresh rate, mode timings, VRR and connector identity must be “unknown/unsupported” unless sourced from a validated driver/EDID path.
8. **GPU sharing/ownership:** Firmware, OS runtime, an integrated GPU, a discrete GPU, and monitor routing may share or transfer output ownership. PCI vendor/device ID alone cannot tell Seyrix which controller currently drives a given cable.
9. **Full-frame coherence:** Aero currently composes damage batches, not a full display-sized scanout image. A page-flipping backend must preserve untouched pixels or have Aero produce a complete next frame; copying dirty rows into an active buffer remains unsynchronized.
10. **QEMU versus physical timing:** QEMU validates an emulated protocol state machine and the kernel's software ownership rules. Its virtual scanout, host display frontend and scheduler do not model the target panel's physical timing guarantee.

**Unresolved selection:** The first physical GPU must be selected only after the exact test card/system and publicly supportable programming/firmware dependencies are confirmed. The RTX 5070 Ti is present on the primary PC, but its presence is not a recommendation to initialize it first.

## 15. Exact implementation prerequisites

Before Phase 9G.1 code begins, convert these design decisions into the versioned core contract without changing the working presentation path:

1. Define stable device/output/mode/session/buffer/submission IDs with generations and an extensible ABI version/size scheme.
2. Define error codes and the independent capabilities for page flip, vblank counters/events, scanout activation, command completion, old-buffer release, hotplug, supported formats and import/mapping.
3. Specify output lease authority and how legacy GFX_ACQUIRE competes for the same output. Guarantee exactly one active writer and preserve the existing behavior for processes without display capability.
4. Specify the initial copy-submit contract, including when the caller may reuse source memory, the synchronous copy-completion point, damage semantics, and how complete-frame contents are maintained across backbuffers.
5. Set checked maximum dimensions, per-session/global byte budgets, buffer count, queue depth, event-queue behavior, stride rules and arithmetic overflow handling.
6. Define every buffer state and transition, including close, process exit, disconnect, timeout, command rejection, driver reset, activation failure and uncertain DMA/scanout shutdown.
7. Define DMA reachability, coherency, address width, page alignment, scatter/gather and quiesce requirements. Add an IOMMU or explicitly bounded and reviewed physical-device DMA policy before trusting a physical GPU.
8. Define driver resource ownership and safe BAR sizing/mapping, including a strictly read-only inventory path and rules for when PCI decode/bus mastering may be enabled.
9. Define interrupt-to-event handoff and which context may release buffers, wake Aero, or allocate memory.
10. Define firmware-framebuffer ownership, console/panic behavior, GFX compatibility, native commit, abort-before-commit and post-commit recovery guarantees.
11. Freeze the initial VirtIO protocol version/features and QEMU device configuration, with a test-only output path that cannot accidentally use 3D/host-blob behavior.
12. Select exact physical test hardware, monitor, firmware, documented source material, and rollback method before 9G.3/9G.4 implementation. Physical register access remains gated on explicit authorization.

**Phase boundary:** Phase 9G.0 ends with this report, the canonical ISO rebuild, QEMU/host regression evidence and the documentation commit. No driver, syscall, graphics, Aero, or hardware-register implementation is started here. Phase 9G.1 must be separately initiated.
