# Patriot Burst 4 KiB physical storage test preparation

Date: October 13, 2026 (Europe/Budapest). Branch `fix/kernel-hardening`, commit `e77e53212c837599fd192903c5d04aff86dae608`.

**STOP BEFORE PHYSICAL WRITE. A conditional off-disk scratch allocation is recorded; activation is blocked on fresh Seyrix identity/GPT evidence and a reviewed 4 KiB-only executable candidate.** No physical write, flush, raw-disk access, formatting, partition modification, USB flashing or merge was performed. Prior WSL documentation changes were preserved. A subsequently reproduced read-only build defect required the narrowly scoped power_sync.c fix documented in the follow-up below; no storage authorization or test assertion was weakened.

## Device evidence captured read-only

Windows `Get-Disk` and `Get-Partition` were used only for inventory. Disk numbers are display references, never authorization keys.

| Identity field | October 13 observation |
|---|---|
| Model | `Patriot Burst` |
| ATA serial reported by Windows | `7FEF070A0C0800285881` |
| Capacity | 240057409536 bytes; 468862128 logical sectors |
| Logical / physical sector size | 512 / 512 bytes |
| Bus | SATA |
| Controller location | `Integrated : Bus 2 : Device 0 : Function 1 : Adapter 0 : Port 4` |
| Seyrix compiled controller profile | `0000:02:00.1`, AHCI port 4; must be freshly verified in Seyrix, including PCI vendor/device and segment |
| WWN | Not established by this inventory; existing compiled profile expects ATA WWN not advertised, requiring fresh IDENTIFY confirmation |
| FLUSH CACHE EXT | Not established by Windows inventory; must be freshly confirmed from ATA IDENTIFY |
| System role | **IsSystem=True**; Patriot partition 1 is the Windows EFI System Partition |

The Patriot has an EFI System Partition at LBA 2048..2099199 and a Basic partition at LBA 2099200..468858879 (derived from observed offsets/sizes). The proposed scratch follows these partitions, but Windows partition inventory does not validate raw GPT CRCs, backup metadata placement or historical ownership.

Protected Windows NVMe is `KINGSTON SFYRSK1000G`, serial `0000_0000_0000_0000_0026_B728_37A8_F345.`, capacity 1000204886016 bytes; IsBoot=True. Toshiba 2 TB was absent from this Windows inventory. Absence does not prove physical disconnection or authorization to use another disk. Boot USB is also outside the write grant.

Because the Patriot holds Windows boot files, do not repartition or use the whole-device disposable procedure. Disconnect the protected NVMe and Toshiba for the Seyrix test while powered off; boot directly from already prepared UEFI media. Their disconnection is an operator step, not something done in this session. Reconnecting them later may be necessary for Windows boot.

## Source review and existing mechanism

Inspected AHCI submission/completion/cleanup in `kernel/drivers/ahci.c`; identity/command construction in `ahci_model.c` through supported fixtures; block authorization/bounds in `block.c`; GPT audits in `gpt.c`; acceptance engine/profile and `physical_acceptance_ahci.inc`; filesystem entry points in `kernel/fs/fat32.c`, `vfs.c`, and `sxfs_kernel.c`; build/image scripts and existing acceptance reports.

- Legacy `PhysicalStorageWriteTest` is unconditionally fenced by `scripts/Build.ps1`. It must remain fenced. Its image script is not an approved execution path.
- Current isolated `PhysicalAcceptance` mode starts disarmed, pins exact model/serial/WWN/geometry/controller/port, requires unique identity and retained handle/registry ID, rescans topology and reissues IDENTIFY repeatedly, checks both GPT copies and excludes partitions/metadata. Two fresh runtime phrases precede arming. NVMe, VirtIO and USB storage paths are omitted; AHCI and block submission independently constrain the target.
- **Current acceptance is not the requested test:** it grants LBA 468861000..468861031 (16 KiB), performs six transfers totaling 47 sectors with six flushes, and finishes by writing the full 16 KiB window. Its embedded 4 KiB step at offset 8 does not make the overall procedure a 4 KiB-only test. Do not use any existing 16 KiB image for this request.
- Its disposable acknowledgement deliberately permits unknown historical scratch ownership after signature/structural checks. That is weaker than this request's explicit reservation requirement. Unpartitioned or zero-filled space is not proof of ownership. A manifest alone is not a runtime grant. No existing fence was weakened to bypass this distinction.
- GPT audits validate protective MBR, both headers/arrays and matching layout, usable bounds and partition exclusion. Bounded signature sampling rejects recognized structures but cannot establish absence of unsupported/vendor/orphan ownership. No GPT writes are necessary or authorized here.
- FAT32 reads existing media. SXFS writable filesystem mounting requires its isolated VirtIO identity and exclusive writer claim; it is not a general physical SATA write grant. This test must remain raw scratch I/O without mounting or formatting a disk filesystem.
- AHCI copies writes into a controller-owned DMA bounce region and keeps command/FIS/PRDT/bounce storage valid during asynchronous IRQ-driven completion. Completion checks PxCI/task-file/FIS/link and transferred length. Timeouts retain failed-port DMA; cleanup releases regions only after controller/port quiescence and otherwise quarantines them. Submitted write/flush failures are classified as unknown, with no automatic retry. These source/test properties are not proof of real hardware coherency or completion.

## Proposed explicit reservation — NOT YET OWNED

Proposed sole range: **LBA 468861000..468861007 inclusive**, eight 512-byte sectors, exactly **4096 bytes**. Byte interval `[240056832000, 240056836096)`. It is 4 KiB aligned and within the old candidate window, but it has **not been reserved or authorized for execution**.

The operator must confirm that this exact range on this exact serial is exclusively disposable for this test, unused by every filesystem, boot loader, RAID/LVM layer or other owner, and will remain reserved through the verification boot. If that cannot be established, refuse the test. Do not resolve ambiguity by formatting, partitioning, writing reservation markers, trusting a disk number or broadening the range.

Live read-only Seyrix preflight must independently pass both GPT audits and exclusion of this entire eight-sector interval from every partition and actual GPT metadata extent. Check contiguous scratch signatures and existing conservative whole-device samples. Record disk GUID, all partition ranges and actual metadata ranges. Capture baseline scratch bytes/hash using a read-only path where available; failure or recognized signatures reject. Historical reports are supporting context, not fresh authorization.

## Deterministic pattern prepared

Local payload: `build/verification/patriot-4k-preparation/expected-4096.bin`; size 4096 bytes. Generator: `make-pattern.py`; proposed record: `proposed-test.json` in the same directory. These files do not access a device or authorize a write.

Seed: ASCII `PATRIOT-4K-20261013-PREP:v1`. Initialize uint32 state to 2166136261; for each seed byte apply `(state XOR byte) * 16777619` modulo 2^32. For each output byte, perform xorshift32 (left 13, right 17, left 5, retaining uint32 semantics), then select ASCII `0123456789abcdef[state & 15]`. Reconstruct all 4096 bytes independently after reboot.

SHA-256: `5d399f8f7b71dd7703665cbd7c2d790691b32d01471cdf2cc1ec09e351c1fd99`.

CRC32: `411c632e`. SHA/CRC corroborate integrity; acceptance still requires byte-for-byte comparison of all 4096 bytes. These are expected payload hashes, **not physical readback hashes**.

## Required 4 KiB candidate before execution

No compliant executable image was produced in this preparation. Before requesting final write approval, prepare and review a distinct immutable profile and image which:

1. Pins the exact live identity, controller identity/topology and confirmed reservation above; boot is disarmed and cannot acquire an ordinary filesystem writer grant.
2. Narrows both engine and independent block/AHCI submission limits to these eight sectors; has one eight-sector WRITE DMA EXT, one FLUSH CACHE EXT and one eight-sector readback. No extra boundary writes, restoration or metadata writes are allowed.
3. Rejects missing reservation, changed identity/topology, duplicates, unknown ownership, GPT mismatch/overlap, failed state or absent flush support before arming and immediately before submission.
4. Uses fresh displayed runtime confirmation tied to the image/profile and exact identity/range. The first physical write remains subject to separate explicit operator confirmation. Do not enter either old acceptance image's destructive phrases.
5. Has a separate read-only verification build/path whose physical write and flush execution is unavailable, reconstructing exactly this seed/range and comparing every byte after a fresh boot.
6. Passes existing fences plus targeted host/QEMU tests for the narrower profile: end-exclusive bounds, wrong/duplicate identity, changed controller/port/WWN/geometry, reservation refusal, GPT corruption/overlap, protected-device zero write/flush counts, timeout/unknown outcome/no retry, and read-only fresh-boot verification. Snapshot and hash the exact tested image.

## Physical stages and evidence template

| Stage | Current result | Required evidence |
|---|---|---|
| A: Physical boot/controller discovery | NOT RUN this session | UEFI boot log/photo; PCI vendor/device/BDF; AHCI port; protected-drive disconnection confirmed |
| B: Exact identity | Windows inventory PASS; fresh Seyrix gate NOT RUN | Raw/canonical IDENTIFY model+serial, WWN presence/value, sectors/sector size, FLUSH CACHE EXT, unique match |
| C: Scratch ownership | NOT RUN / BLOCKED | Explicit exclusive reservation, fresh reciprocal GPT/array audits, excluded partition/metadata ranges and signature results |
| D: Write/flush/readback | NOT RUN | Exact approved image SHA256, confirmation, LBA/count, each command/error status, expected/observed hashes and 4096-byte equality |
| E: Fresh-boot persistence | NOT RUN | Separate boot ID/evidence after D; same payload; read-only image hash; actual observed hash/equality; zero write/flush activity |
| F: Preparation report | PASS | This report and seven successful existing regression entrypoints; executable preparation still blocked |

Stop on any failure. Unknown outcome is neither FAIL-with-safe-retry nor PASS: record UNKNOWN, disarm, issue no further destructive I/O, retain/quarantine DMA, and perform only reviewed read-only diagnostics after confirmed quiescence. Do not power-cycle while commands/DMA are outstanding. Orderly reboot after successful flush and completed readback establishes reboot persistence; it is not evidence of sudden-power-loss durability.

Record actual mismatch byte index, expected/observed byte, ATA task-file/FIS/PxCI/PxSACT/interrupt state, transferred length, timeout, DMA cleanup/quarantine status and operator action. Leave physical result fields NOT RUN until actual evidence arrives.

## Regression commands executed

From repository root: `pwsh -NoProfile -File tests/<name>.ps1` for each row below. All seven scripts exited **0**. Evidence: `build/verification/patriot-4k-preparation/results.json` and individual `.log` files. These execute native fixtures and refusal gates, not physical storage operations. They validate the existing 16 KiB implementation; no 4 KiB candidate coverage is claimed.

| Entry point | Result |
|---|---|
| PhysicalAcceptanceHost | PASS |
| AhciAcceptanceHost | PASS |
| PhysicalOwnershipFence | PASS |
| PhysicalAcceptanceFence | PASS |
| PartitionPreflightHost | PASS |
| StorageHost | PASS |
| AhciHost | PASS |

Pattern generation exited 0 and asserts length 4096. No physical write support or persistence success is claimed. QEMU acceptance was not rerun in this session. Current blockers are explicit scratch ownership, fresh physical preflight and a narrower reviewed executable candidate; final first-write confirmation must follow those gates.

## Follow-up: whole-device authority and read-only preparation

The operator subsequently authorized destructive Seyrix testing on the entire Patriot SSD, while explicitly stating that the exact proposed range had not been independently verified and **no write is permitted yet**. This removes the need to assert that historical unknown scratch bytes are valuable, but does not bypass identity, GPT exclusion, protected-device safeguards or final first-write confirmation.

An explicit off-disk allocation is now recorded in `patriot-4k-scratch-reservation.json`: reservation `PATRIOT-4K-20261013-PREP-v1`, exclusively for this test at LBA 468861000..468861007. It is **inactive pending live identity and metadata clearance**, is not an executable grant and changes no disk sectors. No dedicated partition is created: creating one would itself be a physical metadata write before the requested stop/confirmation boundary.

Fresh Windows inventory again matched model, serial, 240057409536-byte capacity, 512-byte sectors and bus 2/device 0/function 1/port 4. A unique match was required across all these fields before deriving its physical-drive read handle; no disk number was used as an identity criterion. Opening the device with .NET FileAccess.Read failed: `Access to the path '\\.\PhysicalDrive1' is denied.` No raw-sector bytes were captured; the attempt wrote no sectors. This is a host permissions limitation, not a GPT PASS or FAIL. The process returned normally after recording the caught exception in `build/verification/patriot-4k-preparation/raw-read-status.txt`.

Use a standalone read-only Seyrix preflight boot for the missing actual ATA identity, both GPT copies and signature evidence. That mode still audits the old larger 32-sector window, which includes the proposed eight-sector reservation; clearance of the larger window is conservative for exclusion, but it is not a write grant. The read-only image's symbol fence excludes `block_write`, `block_flush`, writable callbacks, arming and legacy destructive entry points. Controller reset/ownership and reads may occur; protected drives should be physically disconnected while powered off. No USB flashing or physical boot is performed here.

The current older acceptance image remains unsuitable because it overwrites 16 KiB. Do not type its destructive confirmation phrases. A new narrowly bounded 4 KiB writer and separate read-only verifier still require implementation/review/testing before final physical-write approval can be requested. The first-write question remains deliberately pending until it describes a tested exact image and freshly cleared reservation.

### Verified preparation build defect

Building `scripts/New-PhysicalPartitionPreflightImage.ps1` initially exited **1**: its linker could not resolve `block_flush` referenced from `kernel/firmware/power_sync.c`. Read-only `SEYRIX_STORAGE_IDENTITY` builds intentionally omit this function from block.c. Root cause was established before editing. Added a compile-time branch that returns `BLOCK_UNSUPPORTED` for the flush-required case in identity/diagnostic builds while retaining the existing call in ordinary and physical-acceptance builds. No flush implementation or write authorization was added.

`pwsh -NoProfile -File tests/PowerSyncHost.ps1` then exited **0**, preserving ordinary writable/read-only/offline/failure/timeout expectations. The read-only preflight packaging retry successfully linked the kernel and passed its required/forbidden symbol gates and boot-image positive/negative structural checks; full packaged QEMU completion is recorded below when finished. Initial and retry logs: `build/verification/patriot-4k-preparation/preflight-build.log` and `preflight-build-retry.log`. The source exception to the earlier documentation-only statement is solely `kernel/firmware/power_sync.c`, for this reproduced build failure.

### Completed read-only artifact

`pwsh -NoProfile -File scripts/New-PhysicalPartitionPreflightImage.ps1` retry exited **0**. Its packaged image passed all **11 UEFI QEMU diagnostic cases**, including identity/topology mismatch, duplicate identity, absent/clear/overlapping/corrupt/mismatched GPT, unknown content and signatures. Both additional boot-visibility runs (COM1 present/absent) passed. Tested virtual disks received zero writes/flushes, and backing fixture hashes were unchanged. Six packaging host entrypoints and image structural/negative checks passed. Production PowerSyncHost also passed separately.

Ready read-only image (not flashed or physically booted):

`build/physical-phase7d-partition-preflight-20261013-223840/seyrix-phase7d-partition-preflight-uefi.img`

Size: 134217728 bytes. SHA256:

`87728F690ACA39541466AFA300D368684528A84298ED412A9461EE9EF454C059`

The adjacent `manifest.json`, source snapshot, kernel map and verification directories retain the exact compiled/tested evidence. Physical status remains NOT RUN. This is the diagnostic image only, not a 4 KiB writer. Hash-match the image before an operator-managed standalone boot from suitable prepared media; no automatic flashing is authorized or performed by this task.

Required next evidence: displayed exact ATA model/serial/WWN/geometry/flush support, matching AHCI PCI identity and port, unique match, both GPT audit results, partition bounds, contiguous scratch/signature result, and protected-drive disconnection. If any check fails, the reservation stays inactive. Once that evidence clears the range, complete and test the narrowed 4 KiB candidate, then request separate confirmation naming its exact image hash, Patriot identity and LBA 468861000..468861007 before the first physical write.

## 2026-10-14 continuation

The user reports successful physical read-only preflight: Patriot identity/serial/AHCI port PASS, FLUSH CACHE EXT PASS, GPT structural clearance PASS. Scratch ownership remains PENDING and physical writes/flushes NOT ARMED. No photos or machine-captured physical logs were supplied in this continuation; the reviewed preflight establishes advertised flush capability, not executed flush success. The earlier Toshiba mismatch is consistent with exact-target rejection, but its event evidence is unavailable.

See [the 4 KiB engineering report](phase7d-4k-engineering-report.md) and [the provenance record](phase7d-physical-observations-20261014.json) for the separate blocked 4 KiB candidate, read-only verifier, regression evidence and remaining risks. The off-disk reservation remains inactive. Physical write/readback/persistence are NOT RUN; no prior 16 KiB image is approved for this task. Fresh clearance, ownership and separate explicit approval are still required; the preparation binary cannot be armed.
