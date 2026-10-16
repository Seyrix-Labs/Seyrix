# Phase 8B.3 — Independent Read-Only Reboot Verification

## 1. Architecture and design decisions

Phase 8B.3 adds a verifier build with its own output root, `build/usb-storage-reboot-verifier`, source allowlist, boot path, ISO, and linked-symbol audit. The host fixture tool creates a fixed ABI v1 binary manifest (8,938 bytes) outside the kernel. The manifest binds the run ID, target identity and USB topology, storage interface/descriptors, capacity, sector size, exact scratch LBA/count, original snapshot, expected pattern, creation/expiry times, and CRC.

The verifier starts through a dedicated `SEYRIX_USB_STORAGE_REBOOT_VERIFIER` path. It does not mount the module as a filesystem, initialize the block registry or filesystem stack, create a shell, or start syscalls. It validates the manifest before retaining its pointer, requires one unique matching storage identity, rediscovers the target's descriptors and SCSI identity, checks capacity and block size, then issues one exact-interval read. It compares the full 4,096-byte buffer against both complete manifest states. It never has a restore or write operation.

The verifier uses only the read-only BOT/SCSI implementation shared with the existing diagnostic. A compile-time profile permits inquiry, sense, capacity, readiness, VPD identity, and READ(10)/(16); the host BOT allowlist test confirms that write, flush, format, unmap, write-same, ATA pass-through, and zone-management commands are rejected before transport submission.

The QEMU harness starts Boot A and Boot B as separate QEMU processes with different process IDs whenever the case reaches guest verification. Boot A uses the experimental writer ISO and a disposable raw regular-file image. It records the writer's structured transaction result, performs whole-image comparison, and exits QEMU. Boot B uses a separately built verifier ISO and the same backing file, with every attached backend read-only. It rediscovers the target and has no shared kernel, authorization, controller, or DMA state with Boot A. QMP block statistics are collected for guest boots that start; the host performs the final whole-image comparison for all cases, including failures rejected before a guest boot.

The manifest's age is checked by the host both before verifier compilation and immediately before packaging. The verifier guest has no trustworthy wall clock, so it validates manifest structure, CRC, and time-window consistency but cannot enforce current wall-clock expiry itself.

## 2. Complete changed-file list

Modified files:

- `kernel/arch/x86_64/pit.c`
- `kernel/core/main.c`
- `kernel/drivers/usb/usb.c`
- `kernel/drivers/usb/usb_storage.c`
- `kernel/drivers/usb/xhci.c`
- `kernel/drivers/usb/xhci_device.c`
- `kernel/drivers/usb/xhci_internal.h`
- `kernel/include/seyrix/usb.h`
- `kernel/include/seyrix/usb_storage.h`
- `kernel/include/seyrix/xhci.h`
- `scripts/Build.ps1`
- `scripts/New-Image.ps1`
- `tests/UsbTopology.ps1`
- `tests/usbwrite/usb_write_host.c`

New files:

- `kernel/drivers/usb/usb_reboot_verify_support.c`
- `kernel/include/seyrix/usb_reboot_verify.h`
- `tests/UsbStorageRebootVerificationQemu.ps1`
- `tests/usbwrite/reboot_fixture.py`
- `docs/phase8b3-reboot-verification-report.md`

The pre-existing untracked `artifacts/phase8a-usb-storage-readonly/` directory was not changed and is not part of this file list.

## 3. Writer/verifier build separation

- Writer and verifier artifacts are emitted to different build roots and ISO names. The verifier has its own source allowlist and requires an externally generated, confined, regular-file manifest.
- The verifier source allowlist excludes the generic block registry, block write/flush implementation, filesystem, VFS, and physical storage authorization paths. Its kernel entry ends in an idle loop after producing its result.
- `Build.ps1` links verifier function/data sections with garbage collection and rejects a link map containing `experimental_exchange`, `experimental_write_cdb`, `usb_storage_experimental_transaction`, `block_write`, `block_flush`, `block_register`, `physical_storage_write`, or `phase7d`.
- The generated `build/usb-storage-reboot-verifier/verifier-build.json` reports `contains_writer=false`, `contains_block_registry=false`, and `contains_filesystem=false`; its link audit is `PASS`. The audited map SHA-256 is `55509894ea2fde9c1ce4edfdb3d89df2bba87e5afd4fd9b8453c40ba43fde5ef` for the recorded build.
- `tests/UsbTopology.ps1` now compiles the reboot-verifier BOT profile and proves prohibited CDBs are rejected before any bulk callback. The existing production and read-only diagnostic profiles are also checked.
- The normal build remains the default. The writer remains opt-in and isolated. No generic write support, filesystem write support, Phase 7D authorization, physical disk access, or USB passthrough was added.

## 4. Fresh-process reboot test matrix

`tests/UsbStorageRebootVerificationQemu.ps1` completed all 18 cases. Every actual classification matched its expected classification. Fifteen cases booted the verifier kernel in a fresh Boot B process. Invalid-CRC and stale manifests were rejected by host preflight without a verifier boot. The missing-backing case launched no verifier kernel because QEMU safely rejected the absent file. Every Boot A/Boot B pair that booted had distinct QEMU process IDs. The three no-guest cases have no Boot B QMP sample.

| Case | Expected and actual result | Boot B evidence |
|---|---|---|
| 512-byte sectors, WRITE(10) | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| 512-byte sectors, WRITE(16) | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| 4096-byte sectors, WRITE(10) | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| 4096-byte sectors, WRITE(16) | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| First valid scratch boundary | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| Last valid scratch boundary | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier process |
| Unmodified/read-only target | `ORIGINAL_SNAPSHOT` / `ORIGINAL_SNAPSHOT` | Fresh verifier process |
| Mixed scratch bytes | `UNKNOWN_CONTENT` / `UNKNOWN_CONTENT` | Fresh verifier process |
| Wrong device identity | `TARGET_MISMATCH` / `TARGET_MISMATCH` | Fresh verifier process |
| Changed capacity | `TARGET_MISMATCH` / `TARGET_MISMATCH` | Fresh verifier process |
| Changed sector size | `TARGET_MISMATCH` / `TARGET_MISMATCH` | Fresh verifier process |
| Missing target | `TARGET_MISMATCH` / `TARGET_MISMATCH` | Fresh verifier process; no target backend present |
| Duplicate target identity | `TARGET_MISMATCH` / `TARGET_MISMATCH` | Fresh verifier process |
| Target plus decoy device | `EXPECTED_PATTERN` / `EXPECTED_PATTERN` | Fresh verifier selected the unique authorized target |
| Invalid CRC manifest | `VERIFICATION_ERROR` / `VERIFICATION_ERROR` | Host preflight rejection; no guest boot |
| Valid CRC, malformed run ID | `VERIFICATION_ERROR` / `VERIFICATION_ERROR` | Fresh verifier process; malformed value safely encoded |
| Stale manifest | `VERIFICATION_ERROR` / `VERIFICATION_ERROR` | Host preflight rejection; no guest boot |
| Missing backing image | `SAFE_BACKING_FAILURE` / `SAFE_BACKING_FAILURE` | QEMU startup failure; no verifier result emitted |

`SAFE_BACKING_FAILURE` is a host-harness classification for an unavailable test fixture, not an additional guest verifier enum. The missing-file case is recorded as `NOT_EMITTED` from the guest and `HOST_QEMU_STARTUP` by the harness.

## 5. Exact scratch and whole-image verification

The host compared the complete 16 MiB backing file byte-for-byte against the expected image model after Boot A and after each case's Boot B workflow in all 18 cases; all comparisons passed. For successful write cases, QEMU recorded exactly one 4,096-byte write and one flush in Boot A, followed by the writer's immediate exact readback. The intended 4,096-byte scratch interval was the only normal transaction change. For each of the 15 Boot B guest processes, QMP recorded zero write operations and zero flush operations for every block backend present. The invalid-CRC and stale-manifest cases stopped at host preflight, and the missing-backing case stopped at QEMU startup; none has a Boot B QMP sample.

The `changed-capacity` case intentionally truncates the fixture backing file before Boot B to model a capacity change. The full expected-image comparison passed; the narrower “only scratch interval changed” predicate is false for that case because the test deliberately changed image length outside the scratch interval. This is an expected test-fixture mutation, not a verifier write.

The mixed-content case deliberately alters bytes inside the declared scratch interval and expects `UNKNOWN_CONTENT`. The decoy case confirms that only the unique matching target is read; the decoy remains a read-only backend. Cases with no configured target have no target backend to account. Host-preflight and QEMU-startup-only cases have no guest Boot B statistics sample, though their backing files still pass the final host whole-image comparison.

## 6. Target mismatch and unknown-content behavior

The verifier returns `TARGET_MISMATCH` before scratch comparison when the unique target is absent or ambiguous, or when the controller/device identity, USB serial, route, descriptors, SCSI identifiers, capacity, or logical block size differ from the manifest. It returns `VERIFICATION_ERROR` for invalid manifests, target revalidation I/O failures, controller failures, or scratch-read failures. A complete expected-buffer match returns `EXPECTED_PATTERN`; a complete snapshot-buffer match returns `ORIGINAL_SNAPSHOT`; all other byte arrays return `UNKNOWN_CONTENT`.

No partial match, mixed interval, unknown state, mismatch, or error is accepted as a successful write. The verifier performs no writes, flushes, retries, restoration, mounting, or other destructive action.

## 7. Live fault-injection evidence and limits

The live QEMU integration fault is the `original-snapshot` case: Boot A targets a read-only QEMU raw-file backend. The attempted write does not complete as a verified transaction; the writer emits `WRITE_OUTCOME_UNKNOWN` with `write_transport_or_csw_uncertain`, freezes the lease, leaves it unreleased, and does not retry or flush. QEMU records no write or flush operation, and the separate verifier classifies the bytes as `ORIGINAL_SNAPSHOT`. This validates conservative end-to-end behavior for QEMU's read-only target refusal. It does not inject malformed USB packets or a particular xHCI event sequence.

`tests/UsbWriteHost.ps1` runs deterministic host-model simulations for malformed/short CBW, short data OUT, short/malformed/mismatched-tag CSW, residue, failed/phase-error CSW, disconnect, timeout, endpoint stall/recovery, reset failure, DMA uncertainty, lease mismatch, cache timeout/failure, and readback mismatch. The readback-mismatch case verifies that a passed write/flush followed by an unverified readback freezes the lease and prevents another write. These are host-model simulations, not live QEMU USB transport injections.

**Not live-verified:** short USB OUT completion, malformed or mismatched CSW packets, lost completion, disconnect during WRITE, WRITE timeout, SYNCHRONIZE CACHE failure, readback transport failure/mismatch, and xHCI DMA completion uncertainty were not forced through the live QEMU USB transport. No physical hardware validation was performed. They must not be described as live passes.

## 8. DMA quarantine and uncertain transaction behavior

After a submitted experimental WRITE with ambiguous transport/CSW status, the writer returns `WRITE_OUTCOME_UNKNOWN`; it does not retry, issue a recovery reset, flush after the failed write, or restore the snapshot. The xHCI caller freezes and retains the transaction lease. Flush failure and failed/mismatched readback likewise become uncertain and prohibit further writes/restoration.

The existing writer-only xHCI timeout protection remains in place: a request with no completion marks the controller failed/quarantined, masks its interrupts, requests controller halt, disables PCI bus mastering, marks devices inactive, and retains controller/device DMA pages. BOT endpoint recovery alone is not accepted as proof that DMA is quiescent. Host-model tests verify that a later explicit proof of quiescence can retire modeled DMA quarantine without unfreezing an unknown transaction. No timeout or DMA safety rule was relaxed to make tests pass.

## 9. Replay and authorization safety

The QEMU writer harness now persists consumed run IDs in `build/verification/usb-storage-write-run-consumption.json`. An exclusive lock serializes consumers; updates use a temporary file, flush, and atomic replace. An initialization sentinel distinguishes an intentional new ledger from a missing/corrupt half-state. Duplicate IDs, concurrent/stale locks, a missing ledger with an existing sentinel, and malformed/corrupt records fail closed. `run-ledger-regression.json` records duplicate, missing, and corrupt ledger rejection as `PASS`.

This is host-side protection for the local QEMU harness, not persistent one-time authorization for physical devices. The kernel authorization remains bound to its exact compiled run fixture and boot instance. Removing both the ledger and its sentinel allows a new local ledger to be initialized; the mechanism is therefore not tamper-proof or durable against deliberate workspace reset. The guest lacks a trusted clock, so the host freshness checks do not prevent a user from replaying an already-built ISO outside the harness. No persistent authorization claim is made beyond the QEMU host workflow.

## 10. Production and read-only isolation evidence

- The verifier build marker and link map show no experimental writer entry points, generic block write/flush/registration symbols, filesystem, or Phase 7D symbols.
- The verifier BOT allowlist test rejects write, flush, format, unmap, write-same, ATA pass-through, and zone-management CDBs before transport callbacks.
- `UsbTopology.ps1` passes its normal production allowlist, Phase 8A diagnostic allowlist, and new verifier allowlist checks.
- `UsbStorageReadOnlyDiagnosticQemu.ps1` passes on a disposable QEMU image, reads its USB storage/GPT/FAT32 content, initializes no alternative block controller, and reports no writes or flushes.
- `StorageHost.ps1` and `Phase7C2.ps1` pass their generic block, USB BOT/SCSI, GPT, FAT32, VFS, and read-only disk-write assertions.
- The experimental writer is present only in the explicit isolated writer build. The verifier ISO is separate. No physical USB pass-through, raw host disk access, physical storage write authorization, filesystem write support, or boot configuration change was used.

## 11. Regression results

All listed runs completed successfully. The first `UsbBoot.ps1` attempt used build outputs left by different test modes and failed its idle/framebuffer expectation. The raw USB image was then regenerated from the matching regression kernel and UEFI test was rerun successfully.

| Test | Result |
|---|---|
| `tests/UsbStorageWriteQemu.ps1` (Phase 8B.2, 11-case matrix) | PASS |
| `tests/UsbStorageRebootVerificationQemu.ps1` (Phase 8B.3, 18 cases) | PASS |
| `tests/UsbWriteHost.ps1` (including mismatched CSW and readback mismatch additions) | PASS |
| `tests/UsbTopology.ps1` | PASS |
| `tests/UsbStorageReadOnlyDiagnosticQemu.ps1` | PASS |
| `tests/StorageHost.ps1` | PASS |
| `tests/Phase7C2.ps1` | PASS |
| `tests/UsbKeyboard.ps1` | PASS |
| `tests/UsbBoot.ps1` (matching regression ISO and regenerated UEFI image) | PASS |
| `tests/NvmeHost.ps1` | PASS |
| `tests/NvmeDiagnosticHost.ps1` | PASS |
| `tests/AhciHost.ps1` | PASS |
| `tests/AhciAcceptanceHost.ps1` | PASS |
| `tests/Fat32Host.ps1` | PASS |
| `tests/Fat32Qemu.ps1` | PASS |
| `tests/VfsRegression.ps1` | PASS |
| `tests/SxfsVfsHost.ps1` | PASS |
| `tests/SxfsV3VfsHost.ps1` | PASS |
| `tests/Smoke.ps1 -Production` (restored default non-regression image) | PASS |

QEMU, QEMU firmware, xorriso, PowerShell 7, clang/lld, and the configured Python runtime were available. Generated images, QEMU logs, per-case JSON, build markers, and ledger files are under ignored `build/` verification paths; no generated image/log is included in the source changes.

## 12. Remaining risks and recommended next steps

- The QEMU read-only backend refusal does not reproduce real USB short transfers, malformed CSWs, disconnect timing, lost completion, or device firmware behavior. Add a QEMU USB device model or controllable BOT/xHCI fault shim before claiming those live transport faults are covered.
- No physical devices were attached or tested. QEMU results establish only behavior with disposable regular-file-backed virtual storage.
- The host replay ledger protects the local harness only and can be reset by removing both local state files. Any future broader authorization must use an explicitly defined durable trust boundary; this phase does not enable it.
- The guest has no trusted wall clock. A previously built verifier ISO can be launched later; age enforcement is host-side at build/package time.
- Host image comparison validates QEMU's visible backing bytes and block statistics, not hardware cache persistence or real-device power-loss behavior.
- Keep Phase 8B.3 limited to verification and documentation. Do not start physical-write testing or Phase 8B.4 from this branch.
