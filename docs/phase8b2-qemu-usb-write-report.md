# Phase 8B.2: Experimental USB Storage Writes in QEMU

## Result

Phase 8B.2 is implemented behind `SEYRIX_USB_STORAGE_WRITE_EXPERIMENTAL` and verified in QEMU using fresh, 16 MiB, regular-file-backed raw images. The final 11-case matrix passed. No physical storage device was used. No commit was created.

The experiment build is isolated under `build/usb-write-experimental/`; it does not replace the normal `build/seyrix.iso`. The ordinary image was rebuilt after the experiment. The experimental boot does not mount the initramfs, start a shell, or initialize syscalls; its 64-byte boot module is inert.

## Guarded transaction

The run config is generated from the QEMU fixture and bound to its manifest, target path, initial whole-image hash, exact 16 MiB size, scratch snapshot, pattern, and recent creation time. Build and QEMU preflight reject linked files, non-regular files, changed target bytes, and paths outside the dedicated verification directory.

The experimental profile pins the QEMU xHCI PCI identity and location, the QEMU USB storage VID/PID and device revision, USB serial, SCSI INQUIRY strings, capacity and sector size, root port and route, and a unique matching target. VPD pages 0x80 and 0x83 are recorded and rechecked when the device reports them. A connected USB keyboard must type the run-specific confirmation before the target is revalidated and leased.

The leased block root is kept read-only through generic block APIs. Generic write and flush calls return unsupported in this build. The only write path is the private USB BOT transaction, which:

1. Reads the exact 4096-byte interval twice and compares both reads with the external snapshot.
2. Submits one generated WRITE(10) or WRITE(16) command for the compiled interval.
3. Issues one SYNCHRONIZE CACHE(10).
4. Reads the same interval and compares it byte-for-byte with the external pattern.

The actual CDB is logged. A failed or ambiguous WRITE, flush, or readback produces `WRITE_OUTCOME_UNKNOWN`; the transaction does not retry, reset the device, or restore data. The block lease remains frozen. In the experimental build, an xHCI request timeout masks interrupts, disables PCI bus mastering, and retains DMA pages.

## QEMU matrix

Each case used a newly created regular-file-backed raw image. Host verification ran after QEMU exited and checked the complete image, the scratch bytes, the target hash, and any decoy hash. QMP reported per-target write and flush counters.

| Case | Scratch start | Host/QMP result |
|---|---:|---|
| 512-byte sectors, WRITE(10) | LBA 128, 8 blocks | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| 512-byte sectors, WRITE(16) | LBA 128, 8 blocks | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| 4096-byte sectors, WRITE(10) | LBA 128, 1 block | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| 4096-byte sectors, WRITE(16) | LBA 128, 1 block | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| First valid interval edge | LBA 1 | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| Last valid interval edge | LBA 4095 of 4096 | 1 write / 4096 bytes / 1 flush; only scratch interval changed |
| Capacity overrun | Configured start LBA equals block count | Rejected before authorization; 0 writes / 0 bytes / 0 flushes |
| Read-only target | LBA 128 | WRITE rejected; host image unchanged; 0 writes / 0 bytes / 0 flushes |
| Missing run serial | LBA 128 | Target selection rejected; 0 writes / 0 bytes / 0 flushes |
| Duplicate run serial | LBA 128 | Target selection rejected; 0 writes / 0 bytes / 0 flushes |
| Unique target with decoy | LBA 128 | Selected target: 1 write / 4096 bytes / 1 flush; decoy unchanged |

The complete per-case evidence is in the ignored build artifact `build/verification/usb-storage-write-qemu/results.json` and each case directory's `qemu-result.json`, `serial.log`, `blockstats.json`, manifest, config, and raw image. Successful serial logs include the exact CDB, the two matching pre-write reads, the flush, and `USB_WRITE_PASS` after readback.

## Read-only and existing-path audit

- `tests/UsbWriteHost.ps1` passed. It confirms the normal and read-only diagnostic SCSI allowlists reject write, format, unmap, and cache-synchronization commands before transport. Its Phase 8B.1 fault-injection results are host-model evidence, separate from live xHCI evidence.
- `tests/UsbStorageReadOnlyDiagnosticQemu.ps1` passed against a freshly built read-only diagnostic ISO. QEMU booted the USB MBR/FAT32 fixture, exercised the USB keyboard and read-only mount/read flow, and reported zero USB writes and zero flushes.
- The ordinary kernel and ISO built successfully. No Phase 7D-specific source file changed; the ordinary main path remains under the nonexperimental branch.
- The Linux-safe `Start-Process` change in the read-only QEMU runner remains limited to passing `WindowStyle` on Windows.

## Limits and remaining risks

QEMU exercised success paths, read-only command failure, target selection, and interval boundaries. It did not inject a live USB short transfer, malformed CSW, lost completion, device disconnect during WRITE, flush failure, or readback mismatch. The host-only USB write model tests those classes, but they do not prove the kernel/xHCI implementation handles each injected failure identically. The timeout quarantine path compiled in the experimental image but was not forced in the live matrix.

The kernel cannot prove that a QEMU virtual USB device is backed by a regular host file. The dedicated build additionally pins QEMU PCI and USB identities, but those identifiers are not cryptographic. A QEMU machine can still attach a host USB device. The file-backed-only boundary is enforced by the supplied test harness and this test procedure, not by the portable ISO. Do not use the experimental ISO with USB passthrough or real hardware.

The confirmation is one-use within a boot, not protected by a persistent replay ledger across reboots. The kernel has no durable record that a run ID was consumed. The fixture generator creates a new run ID for every case, and the embedded snapshot blocks a second write unless the original state is restored, but replay after a cold boot is not cryptographically prevented. The run-specific phrase is a TTY acknowledgement, not an independent secret or operator credential.

The QEMU host image was checked after QEMU exited, but no reboot or power-loss durability test was performed. This phase intentionally has no restoration path.

## Phase 8B.3 recommendation

Keep the writer closed while adding a separate read-only verifier. After reboot, it should revalidate the full target identity and geometry, then classify the exact scratch interval as the expected pattern, the original snapshot, or unknown. Unknown or mixed bytes must stop for explicit review; they must not trigger an automatic retry or restore.

If restoration is later authorized, use a separate one-time confirmation and the exact external snapshot for the same interval, followed by one flush and exact readback. Keep the transaction manifest and verifier result host-side. Add a persistent replay-consumption mechanism before describing authorization as one-time across reboots.
