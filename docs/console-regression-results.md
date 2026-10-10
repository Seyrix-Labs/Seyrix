# Console regression results — 2026-10-09

Console implementation and non-destructive image validation pass. Physical
hardware acceptance remains pending. No storage policy or destructive image
was changed, and no guest disk-write workload was executed.

| Validation | Result / evidence |
|---|---|
| Production model/renderer/input host tests | PASS: `tests/ConsoleHost.ps1` |
| Complete Phase0–5C kernel regression chain | PASS: `tests/Phase5C.ps1 -SkipClean`; `build/verification/phase1-suite.log`, `phase2-suite.log`, `phase5a-suite.log`, `phase5b-suite.log` and `build/phase5c-{64,128,256}-serial.log` |
| Ordinary shell | PASS at 64/128/256 MiB; command parsing, backspace, long-line rejection, spawn/wait/fault handling, stdin sleeping, exact PMM/handle/process recovery; COM1-absent display/input/clear also pass |
| Host storage/IRQ/DMA/firmware | PASS: StorageHost, NvmeHost, AhciHost, UsbTopology, VirtioHost, Fat32Host, DmaHost, PhysicalBlockHost, Acpi, Pci, Routing, SharedIntx, FramebufferLayout |
| Existing read-only backend QEMU tests | PASS: NVMe/GPT/FAT32/VFS, AHCI mixed NVMe, USB storage mixed backends/hotplug, VirtIO mixed backends, USB-only hub keyboard/hotplug, BIOS and UEFI; 4096-byte-sector variants; forced VirtIO INTx |
| Backend teardown/resource tests | PASS: multi-controller/multi-namespace NVMe, AHCI IRQ sleeping completion and DMA/IRQ/PMM cleanup, VirtIO full lifecycle cleanup |
| Early framebuffer | PASS: all eleven UEFI/no-COM1 milestones plus page fault, missing response and invalid opcode pixels/codes |
| Boot-to-console transitions | PASS: startup checkpoints 8 (before TTY), 11 (after clear), 24 (real Ring3 shell read); UEFI/raw USB/no-COM1 |
| Actual framebuffer scrollback | PASS: final BIOS and UEFI QEMU console captures, USB-only keyboard, normal shell after navigation, reviewed output remains anchored, Home/End/Page/Shift-arrow controls |
| Exact final physical image in QEMU | PASS: raw USB image, UEFI, USB-only keyboard and separate COM1-absent run; `query-blockstats` records **zero boot-medium writes** in both |
| ELF/initramfs/USB-image validation | PASS: non-W+X static x64 LOAD segments, exact initramfs file contents; protective MBR, primary/backup GPT CRCs, FAT32 geometry/mirrors/paths/exact boot files; corruption controls reject mutations |
| Phase7D protected images | PASS: SHA-256 unchanged for all 128 captured image paths; `build/verification/console/protected-images-{before,after}.json` |
| Ordinary outputs | Normal kernel, initramfs, ISO and 128 MiB USB image restored; ordinary ELF/initramfs/USB inspections pass |

The read-only suite ran in an isolated source/build directory:
`build/verification/console/storage-regressions-source`. Its full transcript
and machine-readable PASS are under `build/verification/console/` within
that directory. It exercised 18 existing QEMU cases and the host suites above.
Mixed SATA fixtures retain the existing snapshot-isolated attachment policy;
the tests explicitly reject any observed guest writes and verify image hashes.
Host write-error/gate tests operate on mocks only, never physical disks.
`tests/ConsoleReadOnlyRegression.ps1` reproduces that selected coverage.

The early/transition suite ran in
`build/verification/console/transitions-source`, with 14 early framebuffer
result JSONs and three startup artifact records. These suites validated the
unchanged early rendering path and bounded boot reservation before the final
per-glyph pixel-difference refinement; the final renderer then passed host
full-redraw equivalence checks, the ordinary Phase5C sessions, and final
BIOS/UEFI/raw-image/no-COM1 console tests. The backend suite similarly preceded
the final pixel-difference refinement; no backend code changed afterward.

Dedicated host coverage includes exact-width newline (no double advance),
soft wrapping, CR, eight-column tabs, pending-wrap/cross-row backspace,
cursor bounds, history overwrite/clamping, review/live boundaries, cell
colors/attributes, one-cell updates, repeated-character no-op, full-redraw
pixel equivalence, 12/13/24/101/1024-pixel widths, one-row and partial-cell
heights, 16/24/32-bpp and odd pitches with untouched padding/canaries.
PS/2 tests cover E0 make/break, both Shift keys, caps, Print Screen fake shift
and Pause; HID tests cover navigation and held-key deduplication. Four host
threads concurrently write/navigate; retained completed rows are checked for
exact ordered `thread-order` text, not merely valid pointers.

Final QEMU evidence is under `build/verification/console/final-bios`,
`final-uefi`, `final-physical-image`, `final-physical-no-com1`. Tests consume
navigation before stdin, compare actual VGA screenshots, and verify shell
output afterward. The no-COM1 test requires stable framebuffer samples plus
scheduler idle HLT, avoiding an assumption that a stress workload has finished
after a fixed delay.

The baseline and buffered timing-only runs execute sequentially with no other
QEMU workloads active. Raw counters and timing estimates are retained in
`timing-before-uefi` / `timing-after-uefi`; see `console-performance.md`.
Earlier failed captures (timeout, introduced oversized BSS bootloader failure,
and captures taken during continuing output) remain as investigation evidence
and are excluded from the final PASS and performance comparison.

Phase7D destructive runtime/acceptance suites were intentionally not invoked:
the task explicitly prohibits storage writes and regenerating destructive
acceptance images. Host identity/authorization/scratch-boundary safeguards
passed with the existing operator AHCI changes intact. No physical device was
written, formatted or rescanned by this task. Normal boot discovery and reads
remain the existing kernel behavior.
