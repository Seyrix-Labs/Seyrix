# Development roadmap

Phase 0 — implemented: independent freestanding C17 kernel, Limine entry, serial,
panic, halt, Windows build scripts, real QEMU smoke tests, architecture documents.
Syscall, filesystem, drivers and userland remain scaffolding.

Phase 1 — implemented and verified in BIOS/QEMU: GDT/TSS/IDT, exception reports,
validated/copied Limine map, physical frame allocation, owned four-level paging,
NX/WP permissions and guarded kernel/IST stacks. Windows PowerShell 5.1 normal,
fault and memory tests pass; see verification.md. No GUI or userland.

Phase 2 — implemented: controller-backed hardware IRQs, PIC bootstrap routing,
PIT timer, monotonic time API, synchronization and ownership. See verification.md.

Phase 3 — implemented: single-CPU round-robin kernel threads, guarded stacks,
cooperative context switching, PIT preemption, explicit blocking/waking and deferred
reaping. See scheduler.md and phase3-report.md for verification and limits.

Phase 4 — implemented: isolated Ring 3 processes, private address spaces, guarded
user stacks, a temporary INT 128 test gateway, PIT userspace preemption, contained
faults and deferred process recovery. See processes.md and phase4-report.md.

Phase 5A — implemented: versioned Seyrix native syscall table (`exit`,
`write_debug`, `getpid`), checked user-copy, static ELF64 ET_EXEC loading from a
Limine module, and an independently built hello app. See `syscalls.md`,
`userspace-elf.md`, and `phase5a-report.md`.

Phase 5B — implemented: read-only root initramfs, generic VFS, process-local
descriptors, native open/close/read/seek, VFS ELF loading and exact lifecycle
recovery. See phase5b-report.md.

Phase 5C — implemented: one framebuffer TTY, PS/2 IRQ input, canonical stdin, stdout/stderr, minimal libc/CRT, directory enumeration, native shell and spawn/wait. See phase5c-report.md for measured verification. Writable storage and cwd remain deferred.

Phase 6A — USB keyboard implementation and automated verification delivered:
PCI discovery, xHCI DMA/rings/INTx, USB2 root-device enumeration, HID Boot
keyboard and shared TTY input. Physical hardware acceptance was confirmed by the project owner.
See phase6a-report.md. USB mouse remains deferred; read-only BOT storage is
implemented in Phase7C.2 (see phase7c2-usb-storage-report.md).

Broader Phase 6 — planned: POSIX semantics, dynamic loading, IPC/signals, sockets,
expanded device/input/audio support and software ports.

Phase 7A — kernel/platform storage completion: generic block devices, NVMe
controller/namespace discovery, interrupt-driven read-only block access and
validated GPT partition devices. See phase7a-report.md for measured acceptance.
Writable filesystems, GUI, mouse, networking, audio and SMP remain deferred.

Phase 7C.1 adds read-only AHCI/SATA controllers to the existing block/GPT/VFS
stack, with IRQ completion, DMA ownership/quarantine, and BIOS/UEFI host/guest
validation. Physical SATA acceptance remains pending. See
[the AHCI report](phase7c1-ahci-report.md).
Physical identity/GPT evidence was subsequently supplied; physical SATA write,
flush/readback and reboot-persistence acceptance remain pending under Phase 7D.
Desktop/windowing follows kernel/platform completion under a separately scoped phase.

Phase 7D — writable block transports and isolated physical acceptance workflow
implemented. Automated host/QEMU write/flush/readback, protected-device/range
rejection, uncertain-completion containment and separate virtual reboot persistence
are verified. The fixed disposable Patriot Burst profile requires fresh identity,
both GPTs, scratch clearance and two manual confirmations. Physical write/flush/
readback and physical reboot persistence remain **PENDING**; emulation cannot
complete either gate. The legacy writer remains fenced. See
[the final readiness review](phase7d-final-readiness-review.md) for current image,
test evidence and manual procedure; older Phase 7D reports are historical evidence.

Phase 7E — native power coordinator, storage synchronization, bounded controller
quiescence and BIOS/UEFI reset/shutdown implemented and automatically verified.
Physical reboot and shutdown were confirmed by the user, as recorded in the later
Phase 7F report; the earlier Phase 7E PENDING statements predate that confirmation.
UEFI runtime services/direct firmware setup and filesystem writeback remain
unimplemented. See phase7e-report.md and phase7f-report.md.

Phase 7F — boot instrumentation/stabilization and automated BIOS/UEFI, keyboard,
shell and injected-fault coverage delivered. User-confirmed physical boot sequence:
**PASS**, 20 consecutive boots (10 cold, 10 warm), no black screen observed.
Per-cycle keyboard, `power status` and power-operation evidence remain unverified;
the original intermittent blank-screen cause remains unresolved. This boot result
does not establish physical Phase 7D storage acceptance. See phase7f-report.md.

Phase 8 — planned: evidence-driven Wine feasibility and user-space port.

Each phase needs separate acceptance criteria and explicit scope approval.
Ordering may change with evidence; these are goals, not delivery promises.

Phase 5C adds the first interactive native userspace: one framebuffer-backed TTY,
IRQ-driven legacy keyboard, reserved stdio, write, opendir/readdir, spawn/wait,
minimal libc/CRT and /bin/sh. Broader Phase 6 remains deferred; only the separately
authorized Phase6A USB keyboard scope is being implemented.

Phase6B.1–6B.4 — delivered platform foundations: real-boot ACPI mapping and BSP
LAPIC/IOAPIC vectors, generic PCI config/ECAM/MSI/MSI-X, ACPI PCI INTx routing,
xHCI portability, bounded USB2 hubs and keyboard hotplug. See phase6b1-report.md,
phase6b2-report.md, phase6b3-report.md and phase6b4-report.md for verification and
limits. Broader Phase 6 subsystems remain deferred while kernel/platform storage
completion proceeds in Phase 7A.

Phase 8A — writable filesystem foundation: **COMPLETE for the bounded isolated
QEMU subset**. SXFS supports explicit format/mount, files, directories,
truncate/reclaim, flush and remount through kernel/VFS/native syscalls and shell.
An exact VirtIO identity/geometry grant and exclusive root ownership protect
disposable media. Host fault/metadata/handle tests, distinct-QEMU shutdown/boot
persistence, VFS/scheduler/process/shell/FAT32/storage/power regressions and
ordinary-kernel write rejection pass. The ordinary kernel excludes SXFS;
physical scratch authorization remains unchanged. Limits are 15 non-root objects
and 512 bytes per file; recovery repair and general production writable mounts
remain outside this subset. See [final acceptance](phase8a-final-acceptance.md),
[the design](phase8a-filesystem-design.md) and [the report](phase8a-report.md).
Phase 8B — **COMPLETE for the bounded isolated QEMU scope**. SXFS v2 adds 1 MiB files, 511 non-root
objects, a 16 MiB virtual profile, nested directories, dynamic sector allocation,
zero extension, truncate/reclamation and recovery of the surviving committed bank.
The existing VFS/native API and physical protection remain in force. Exact native
data, separate-QEMU persistence/recovery, allocation/corruption/fault contracts,
full Phase8A regressions and ordinary-kernel protection pass. V1 remains
separately testable and is explicitly rejected by v2; no automatic migration.
See [final acceptance](phase8b-final-acceptance.md), [the design](phase8b-filesystem-design.md)
and [the report](phase8b-report.md). Broader desktop/network/package work remains
unstarted.



Phase 8C — **COMPLETE for the bounded isolated QEMU scope**. SXFS v3 uses
incremental immutable radix metadata, sparse files and reconstructed ownership
with changed-byte allocation deltas. Exact 64 MiB files, 4096 objects, sixteen
directory levels and 256 MiB disposable geometry pass. Measured normal metadata
writes are 5-10 sectors with two flushes. Host fault/corruption and full-volume
recovery, native VFS/descriptor/usercopy/lifetime checks, distinct-QEMU
persistence, three observed live commit-interruption stages, full Phase8A/8B
regressions and ordinary-kernel protection pass. Existing 8A/8B artifacts were
preserved before regression refresh. No physical writable mount, SMP or arbitrary
power-loss safety is claimed. See [design](phase8c-filesystem-design.md),
[report](phase8c-report.md) and [acceptance](phase8c-final-acceptance.md).
Phase 8D — **COMPLETE for bounded single-vCPU QEMU acceptance**. Bounded eager
anonymous regions extend existing process
ownership, with whole-region protect/unmap, private table reclamation, allocation
rollback, full-span usercopy validation and reserved-stack enforcement. No ABI
change or new loader/GUI subsystem. See [audit](phase8d-memory-process-audit.md),
[design](phase8d-design.md), [report](phase8d-report.md) and
[acceptance](phase8d-final-acceptance.md). Broader desktop/network/
Wine/package work remains unstarted.

Phase 8E — **COMPLETE for bounded single-vCPU QEMU acceptance**. Independent
native ELF64 ET_EXEC app builds, bounded argc/argv runtime startup, VFS launch,
shell status/errors and explicit initramfs no-execute policy are implemented.
Host validation and 64/128/256 MiB native QEMU matrix pass with exact recovery.
See [audit](phase8e-executable-audit.md), [design](phase8e-design.md),
[report](phase8e-report.md), [acceptance](phase8e-final-acceptance.md) and
[application development](native-application-development.md).


Phase 8F - **COMPLETE for bounded single-vCPU QEMU acceptance**. Exclusive display leases,
bounded private software tiles, converted/clipped kernel presentation, ordered
USB boot mouse/key events and a separately compiled Ring 3 graphics demo are
implemented. The graphics QEMU matrix at 64/128/256 MiB passes with exact PMM
recovery and sampled framebuffer evidence. See [audit](phase8f-graphics-input-audit.md),
[design](phase8f-design.md), [report](phase8f-report.md),
[acceptance](phase8f-final-acceptance.md) and [native API](native-graphics-api.md).
Physical graphics/mouse portability is unverified. Phase 8G is **COMPLETE** within its single-vCPU QEMU scope: explicit spawn
capability inheritance, bounded IPC and native/security/lifecycle/regression
acceptance passed (see [report](phase8g-report.md) and
[acceptance](phase8g-final-acceptance.md)). Phase 8H is **PENDING**: independent
baseline preparation is recorded, while the Deep Security Scan is **BLOCKED**
before starting because its parent lacks a managed filesystem permission profile.
See [baseline](phase8h-baseline.md), [permission handoff](phase8h-security-audit.md),
[invariants](phase8h-invariants.md), and [coverage plan](phase8h-test-coverage.md).
Existing baseline test results do not satisfy the blocked audit or Phase 8H
acceptance. Nine initial host runners and the full configured Phase 8G chain
passed in an isolated source copy, including 64/128/256 MiB recovery checks;
selected NVMe/AHCI reads, SXFS persistence/live interruption recovery and ordinary
virtual write refusal also passed in a separate copy. See
[baseline results](phase8h-stress-report.md). Phase 9A remains unstarted;
compositor, window manager, Aero and Chroma remain deferred.
