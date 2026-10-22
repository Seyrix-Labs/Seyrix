# Seyrix — Phase 9G.2: VirtIO-GPU 2D

**Date:** 2026-10-22
**Status:** Implementation complete; protocol, compatibility, BIOS QEMU, and UEFI QEMU verification passed.
**Reviewed Phase 9G.1 checkpoint:** `6bc75a2 chore: checkpoint Phase 9G.1 native display core`

Phase 9G.2 adds a modern VirtIO PCI GPU backend for 2D resources in an isolated
QEMU test profile. The normal production build still registers no display
backend. Existing GFX and Aero paths remain compatible. No physical GPU or disk
was accessed, and Phase 9G.3 has not started.

## Checkpoint and implementation

Before implementation, the complete Phase 9G.1 Display Core, host tests, and
documentation were reviewed and committed in the checkpoint above. Phase 8B.5
untracked files and artifact directories remain separate and untouched.

The VirtIO driver binds only the modern PCI device ID `1af4:1050`, uses the
control queue and 2D commands, and requires `VIRTIO_F_VERSION_1`. EDID is
negotiated when offered; VirGL, resource blobs, contexts, and packed queues are
not enabled. Startup requires the QEMU TCG hypervisor identity. The
`-VirtioGpuTest` profile branches to the GPU test harness before normal storage
initialization. QEMU attaches the ISO and, for UEFI, virtual firmware pflash;
it attaches no disk image. Storage driver code remains linked in the shared
source set, but storage initialization is disabled for this profile. The
profile uses its own ISO under
`build/virtio-gpu-test/`; the canonical `build/seyrix.iso` is not replaced.

The Display Core lends the backend a borrowed physical page list only during
its synchronous submit callback. It keeps each buffer allocation until the
backend reports explicit safe reuse or quiescence. The 2D present path creates
a host resource, attaches backing pages, transfers them to the host resource,
sets scanout, flushes, then detaches backing. A successful fenced detach
response establishes that the resource no longer has those guest pages for
later transfer operations. On replacement, the backend reports the old Core
buffer released only after the new `SET_SCANOUT` completes. The old host
resource is tracked and destroyed separately with `RESOURCE_UNREF`; if that
command is uncertain, its ID remains tracked until device reset.

If a request fails after backing may have been exposed, the submitted buffer
remains uncertain until successful device quiescence. Queue DMA memory is
released only after reset completion is observed; if reset cannot be confirmed,
the queue memory is quarantined. This path does not treat command fences as
VBlank. The OASIS fence contract completes command processing, not a hardware
refresh or physical tear-free guarantee.

## OASIS protocol audit

The wire definitions and implementation were checked against the
[OASIS VIRTIO 1.4 specification](https://docs.oasis-open.org/virtio/virtio/v1.4/virtio-v1.4.pdf),
including the PCI capability and GPU device clauses. Compile-time assertions
cover wire structure sizes and important field offsets. The host protocol suite
checks response sizes, fences, status/error handling, EDID bounds and checksum,
format mapping, feature negotiation, PCI capability selection, and queue rules.

| Command | Request bytes | Successful response bytes |
| --- | ---: | ---: |
| `GET_DISPLAY_INFO` | 24 | 408 |
| `RESOURCE_CREATE_2D` | 40 | 24 |
| `RESOURCE_UNREF` | 32 | 24 |
| `SET_SCANOUT` | 48 | 24 |
| `RESOURCE_FLUSH` | 48 | 24 |
| `TRANSFER_TO_HOST_2D` | 56 | 24 |
| `RESOURCE_ATTACH_BACKING` | 32 + 16 × entry count | 24 |
| `RESOURCE_DETACH_BACKING` | 32 | 24 |
| `GET_EDID` | 32 | 1056 |

All GPU error responses are 24 bytes. The 408-byte display-info response
contains the 24-byte header and 16 scanout records of 24 bytes each. The EDID
response is 1056 bytes and contains the 24-byte header, size and padding fields,
and the 1024-byte data array. `XRGB8888` maps to
`B8G8R8X8_UNORM` (format 2); on the x86-64 little-endian target, the pixel
memory byte order is B, G, R, X.

The driver uses split queue 0 with queue size 2. OASIS requires a non-packed
queue size to be zero or a power of two; the protocol host test checks valid
power-of-two limits and rejects non-power-of-two values. No EVENT_IDX,
notification-data, or packed-ring feature is negotiated. PCI parsing accepts
extended `cap_len`, uses the first supported instance of a capability type,
skips reserved configuration types and reserved BARs, and ignores the
undefined `id` field for types that do not define it. The selected transport
regions are checked against their BAR size before mapping.

## Verification

| Check | Result | Evidence |
| --- | --- | --- |
| VirtIO protocol host suite | PASS | `tests/VirtioGpuProtocolHost.ps1`; [results](../build/verification/phase9g2/virtio-gpu-protocol-host-results.json) |
| Phase 9G.2 QEMU BIOS and UEFI | PASS | `tests/Phase9G2Qemu.ps1`; [runner results](../build/verification/phase9g2/qemu-results.json) |
| Display Core host regression | PASS | `tests/DisplayHost.ps1` |
| GFX, console, USB, and IPC host regressions | PASS | `tests/Phase8FHost.ps1` |
| Production Aero UI host regression | PASS | `tests/Phase9EHost.ps1` |
| Standard-profile compile check | PASS | `kernel/core/main.c` and `kernel/drivers/display.c` compiled without the VirtIO test define using the kernel warning-as-error flags |

QEMU used TCG, q35, one vCPU, 512 MiB RAM, no VGA device, and no physical disk.
For both BIOS and UEFI, the runner captured two 640×480 checkerboards and
verified the sampled blue/red and yellow/green pixels. Serial output reported
successful two-buffer replacement, safe backing release, resource teardown,
and reset. The test is emulator evidence only; it does not establish behavior
on a physical GPU or monitor.

## Limitations and next phase boundary

The exercised path is limited to OASIS VirtIO 1.4 modern PCI 2D in QEMU TCG.
No physical GPU registers were modified, no physical disks were accessed, and
no hardware handoff, refresh timing, or VBlank behavior was tested. The normal
production build continues to use the existing Limine framebuffer and graphics
paths. No unresolved protocol or DMA lifetime issue was found in the reviewed
2D path. Uncertain operations retain buffers or queue DMA until quiescence is
proven. The QEMU run covered normal reset and teardown; it did not inject a
device reset timeout. Phase 9G.3 remains unstarted, and nothing was pushed to
GitHub.
