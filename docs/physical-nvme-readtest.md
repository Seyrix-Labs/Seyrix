# Phase 7A physical read test — 2026-10-07

Boot `build/verification/physical-nvme-readtest/seyrix-ordinary-nvme-readtest-uefi.img`, then type:

```
storage
storage readtest
```

This is a fresh ordinary 128 MiB raw UEFI image with NVMe enabled normally, default interrupt selection and all diagnostic/probe/freeze/trace modes disabled. The shell remains interactive. `storage` reports cached discovery; `storage readtest` exercises actual reads. Physical NVMe/Phase 7A validation remains **pending until `READ TEST PASS` is observed on the real machine**.

## What the command does

The command selects the earliest still-registered root NVMe namespace (smallest live block-device ID), never a partition. A normal kernel worker with interrupts enabled calls the existing production `block_read` → NVMe `read_blocks` → queue submission/IRQ completion path. The syscall waiter uses the existing GS-aware blocking gateway, then reaps the worker. Requests are serialized; no new driver bypass, polling completion mode or initialization architecture is introduced.

1. Read LBA 0, one block, into a kernel buffer.
2. Read LBA 0 again into a different buffer and compare **every byte**.
3. If the namespace has at least two blocks and its current production transfer limit permits it, read two blocks at LBA 0. The byte count is also bounded by `NVME_TRANSFER`; buffers support the existing 512–4096-byte sector formats. Verify its first block still matches the original.
4. Print `READ TEST PASS`, or stop at the exact reported failure. An unsupported two-block transfer is explicitly reported as `Multi-block SKIP` with the capacity/transfer-limit reason; the two single-block reads must still succeed and match.

Each submitted read prints its attempt number, device name, LBA, block count, byte count, production completion status and a full-buffer **FNV-1a 64-bit** checksum. Failed reads print `checksum=unavailable` and their returned block status, such as `BLOCK_BUSY`, `BLOCK_IO` or `BLOCK_TIMEOUT`. Byte mismatches, absent devices, invalid context/geometry, concurrent requests and worker allocation failures have explicit failure messages. A block status is the transport result exposed by the production path, not a claimed diagnosis of an unknown hardware cause.

Example format (the hash depends on the actual disk contents):

```
Read 1: device=nvme0n1 LBA=0 blocks=1 bytes=512 completion=BLOCK_OK FNV1a64=0x...
Read 2: device=nvme0n1 LBA=0 blocks=1 bytes=512 completion=BLOCK_OK FNV1a64=0x...
Repeated LBA 0 bytes: IDENTICAL
Read 3: device=nvme0n1 LBA=0 blocks=2 bytes=1024 completion=BLOCK_OK FNV1a64=0x...
READ TEST PASS
```

## Strict read-only scope

The test only invokes the registered production NVMe read callback. That callback constructs I/O opcode **0x02 (Read)**. The command never calls Write, Flush, DSM/TRIM, Format, Identify, GPT scan/publication, controller initialization, shutdown, reset or registry mutation. It reads only LBAs 0 and 1, within namespace bounds. The existing production transport failure handling remains in force; the test adds no reset/recovery behavior. Kernel buffers receive data through the existing DMA bounce/PRP and copy path. FNV-1a is a consistency checksum, not a cryptographic authenticity test.

The existing `storage` syscall is extended with operation argument 1; argument 0 remains the inventory report. No syscall numbers or existing commands change. `help` lists `storage [readtest]`. Discovery state and partitions remain intact after repeated successful tests, and normal shell commands remain available.

## Verification and artifacts

Final ordinary raw UEFI shell tests passed with no controller (exact no-device failure), one controller/two namespaces/four GPT partitions at 512-byte sectors, and two controllers/three namespaces/six partitions at 4096-byte sectors. Positive cases ran the readtest twice; checksums matched independently computed hashes of the fixture's actual first sector and first two sectors. Both discovery inventory and read-only fixture hashes remained unchanged. Shell `hello` and `clear` continued working.

The production host fault harness additionally verified successful readtest submission of exactly three Read operations, repeated-byte mismatch rejection, multi-block-prefix mismatch rejection, explicit single-block-limit skip, busy transport failure and invalid worker-context rejection. Existing NVMe queue/fault/cleanup checks passed. `tests/Phase7A.ps1 -RuntimeOnly` passed its storage/NVMe/DMA host checks and all 16 BIOS/UEFI, 512/4096-byte, single/dual/multiple-namespace, MSI-X/INTx guest cases, including ownership accounting. The Phase 0–6 chain was not rerun. Normal shell/hello/clear checks with COM1 absent also passed.

`artifacts.json` and `SHA256SUMS.txt` identify the physical image; matching ELF/linker map and per-scenario QEMU screenshots, commands, serial output and results are retained in its directory. `readtest-phase7a-regressions.log`, `readtest-host.log`, `readtest-final-build.log` and `readtest-normal-shell.log` record this run. ELF/initramfs/raw GPT/FAT32/UEFI checks passed. The final build explicitly sets boot, descriptor, startup and console-visibility selectors to 0, with every diagnostic/regression switch absent. Ordinary build outputs are restored. No physical device was written by the agent.

On hardware, record `storage` inventory, all read lines/checksums, whether the two-block read ran or was explicitly skipped, and the final PASS/failure text. Emulator results do not complete physical NVMe support.
