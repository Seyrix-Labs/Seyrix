# Phase 7D — unified writable block transport

Implementation date: 2026-10-07. Emulated validation results are recorded below;
physical acceptance is **pending**, and no physical disk was written in this session.

## Generic API and filesystem boundary

`block_write(device, lba, count, const_buffer, exact_length)` and
`block_flush(device)` dispatch through callbacks owned by the generic registry.
Registration remains read-only by default. Drivers explicitly publish write and
flush callbacks with `block_set_writable()` before publishing partitions.
`readable`, `writable`, and `flushable` describe supported operations; `offline`
records retirement/fatal state independently of capabilities. Storage diagnostics
print all three capability flags for roots and partitions.

Reads and writes share `block_validate()`: live registry identity, non-null kernel
buffer, nonzero count, checked count/sector multiplication, exact byte length,
LBA/count overflow and subtraction-based device bounds. Partitions validate their
own range first, check translation overflow, then invoke the same generic API on
the parent, which independently validates parent bounds, online state and
capabilities. Partition flush reaches the parent device cache; it is not a
partition-local cache operation. Unsupported operations return
`BLOCK_UNSUPPORTED` without invoking a driver. Invalid pointers return
`BLOCK_INVALID`; retained offline devices return `BLOCK_OFFLINE`.

Existing retain/release rules still apply: registry/control changes with interrupts
disabled; retained pointers across yielding operations; synchronous driver calls
from an interrupt-enabled worker. Fatal/offline propagation does not free DMA.

GPT and FAT32 have no backend-specific write code. FAT32 remains read-only even
when the underlying block device supports writes. Writable open and file writes still return ROFS through the existing Phase 7B
syscall boundary. Create, mkdir, unlink, rename and truncate have no exposed
Phase 7B VFS/syscall entry points and remain unavailable; no mutation callbacks
were introduced. Unknown syscall numbers retain the existing NOSYS result. No raw write command or write syscall was added to
the normal shell or userspace API.

## Backend implementation and durability

| Backend | Write command/path | Flush eligibility and semantics |
| --- | --- | --- |
| NVMe | NVM Write `0x01`, existing CID, SQ/CQ, bounce and PRP paths; MDTS and 128 KiB internal ceiling | NVM Flush `0x00`, namespace-scoped, published when Identify Controller VWC bit 0 advertises a volatile cache. Namespace write-protection attribute suppresses writes. Flush success is the controller's commitment of prior namespace data/metadata to nonvolatile storage. No synthetic success when flush is unpublished. |
| ATA/AHCI | WRITE DMA EXT `0x35`, LBA48 FIS, command-header W bit, existing PRDT and 128 KiB bounce | FLUSH CACHE EXT `0xEA`, zero data and zero PRDT entries, only when a valid Identify command-set word advertises bit 13. Success means the ATA device completed its specified cache-to-media operation. |
| USB BOT/SCSI | WRITE(10) `0x2A` or WRITE(16) `0x8A`, normal CBW/data-OUT/CSW path, 4 KiB command chunks | MODE SENSE(6) header probes write protection. REPORT SUPPORTED OPERATION CODES positively verifies SYNCHRONIZE CACHE(10) `0x35`; older writable units without that optional reporting command receive a real non-data, non-IMMED SYNCHRONIZE CACHE support probe. Only successful completion enables flush; otherwise it remains unavailable. Read-only/unknown-protection units never receive the probe. SYNCHRONIZE CACHE has IMMED clear, LBA/count zero (all cached blocks); success is the SCSI logical unit's synchronization guarantee. A bridge must honor this contract; Seyrix cannot independently prove power-loss durability. |
| VirtIO Block | `VIRTIO_BLK_T_OUT=1`, read-only feature honored; data descriptor is device-readable, status remains device-writable; existing 64 KiB command chunks | `VIRTIO_BLK_T_FLUSH=4` only with negotiated feature bit 9. Header links directly to the status descriptor, with no data descriptor in the chain. Success has the VirtIO device's flush semantics; ultimate durability also depends on the hypervisor/host backing storage. |

`BLOCK_OK` from write means the full request's commands completed successfully and
the device accepted the bytes. It **does not imply nonvolatile persistence**.
`BLOCK_OK` from flush means the advertised backend operation completed, not that
Seyrix independently tested the device's electrical power-loss behavior. Flush
errors and unsupported flush are never converted to success. Flush does not undo a
write and must not be used as evidence that a failed write did not happen.

No polling completion was introduced. All storage command completion remains IRQ
driven. Control/reset transitions retain their existing bounded control waits.
Writes use the existing transfer sizes and splitting policies of the read path;
USB and VirtIO can split a larger generic request into distinct increasing-LBA
commands. There is no automatic replay of a write command.

## Unknown write outcome and ownership

`BLOCK_WRITE_UNKNOWN` means WRITE OUTCOME UNKNOWN: some/all bytes may have reached
the device, or durability after a submitted flush is uncertain. Submitted write
errors are classified conservatively, including valid error completions that may
have processed a prefix. Pre-submission validation/busy/offline failures retain
ordinary error results. USB and VirtIO also preserve uncertainty if a prior chunk
completed before a later chunk failed. Driver fatal states make retained devices
offline and forbid further requests.

Future writable filesystems must distinguish this result from a retryable read
failure: stop issuing dependent writes, preserve the intended transaction and
uncertain range, and use a recovery protocol/readback after transport recovery.
A readback match alone does not prove power-loss durability. Never automatically
replay an uncertain write or infer that failure means no sectors changed. No
filesystem recovery, journaling or writeback protocol is implemented here.

Bounce data is copied only after ownership/serialization checks. NVMe keeps its
existing queue/CID lifecycle, PRP-list and DMA quarantine rules. AHCI retains one
command per port, DMA32 constraints, byte-count/task-file/FIS/link validation and
engine-stop proof before release. USB keeps controller storage serialization,
CBW/CSW tag/residue checks, sense collection, clear-stall/reset recovery and xHCI
owned DMA pages. CSW recovery may retry the status transfer, never the WRITE CBW.
VirtIO retains barriers, available/used ownership, exact status/used-length
validation, bounded timeout and reset proof before DMA release. Failed teardown
quarantines resources; returning an error does not free in-flight buffers.

## Disposable validation and physical safety

`tests/Phase7D.ps1` runs the prior regressions by default, then host write/failure
contracts and the writable coexistence matrix. `-SkipPriorRegressions` skips only
the prior regression chain. It builds with `-Phase7D`, then restores an ordinary
build in `finally`.

The shared kernel test accepts only 8192-sector 512/4096-byte fixtures with the
exact reservation token at LBA 6000. Every unexpected root aborts validation. The
host harness creates four separate disposable image files, reserves 6000..6255,
and records full-image SHA256 before/after in per-case result JSON. Tests save
original bytes, write deterministic A/B patterns, flush when supported, read
through `block_read()`, compare every byte, restore original bytes, flush and
verify restoration. Cases cover first/last scratch block, one/two blocks, 128 KiB
multi-page transfer, unaligned caller buffers, first/last partition blocks,
partition overflow, arithmetic overflow, exact length, zero count and read-only
rejection. Scratch partitions are removed after each root test. A failed operation
halts the test and preserves its image for diagnosis; it does not blindly retry
an uncertain write to perform restoration.

The normal build contains no destructive test entry point. Physical mode is a
separate `-PhysicalStorageWriteTest` build with exact build confirmation plus
independent, exact keyboard confirmation after boot. Stable expected identity
must be pinned: exact ATA model and serial, WWN value or confirmed absence,
468862128 sectors of 512 bytes, AHCI backend, and PCI controller/port if stable.
The configured serial/WWN/port policy cannot be learned automatically from the
first matching disk. A missing policy creates discovery-only mode, with all
writes and flushes blocked. `sataN` is display information only.

The physical mode displays every discovered root block device and marks every
non-target device PROTECTED / FORBIDDEN, including Windows NVMe and Toshiba SATA.
It suppresses GPT scans in every backend and at the generic GPT entry point, and
suppresses USB synchronization support probes. Discovery and keyboard input are
available without media mutation. Only one full identity match is permitted;
ambiguous identities and mismatches refuse testing. After the exact phrase
`PATRIOT BURST DESTRUCTIVE WRITE TEST` is typed, the retained target is checked
again and re-identified through ATA IDENTIFY before authorization. The generic
block guard then permits only this device, and writes only within
468861000..468861031. All other writes and flushes fail before driver callbacks.

The original 16384 scratch bytes are saved and verified after restoration by the
shared production test. Any failed/unknown outcome disarms the guard and stops
without further writes or flushes. No physical hardware acceptance or host-side
physical-media hash has been performed. Windows NVMe and Toshiba SATA have not
been written by this session.

## Failure matrix

| Condition | Production host verification |
| --- | --- |
| Before submission | Generic invalid/length/count/range/read-only/offline checks; busy ownership rejection with unchanged command counters |
| Failure after submission | NVMe error status, AHCI task-file/error FIS, USB BOT faults, VirtIO error status; unknown outcome and no WRITE replay |
| IRQ loss / timeout | Native scheduler-driven timeout injection for NVMe/AHCI/VirtIO; USB bulk timeout/disconnect and xHCI timeout/quarantine regressions |
| Malformed completion | NVMe CID mismatch; AHCI invalid FIS/error status; BOT wrong status/residue; VirtIO bad descriptor ID/status/used length/index |
| Partial transfer | AHCI transferred-byte mismatch; BOT residue/short-transfer validation; VirtIO used length; NVMe does not expose a read-style transferred-byte count, so submitted errors remain unknown |
| Fatal state / disconnect | NVMe controller fatal; AHCI link/controller loss; USB disconnect/retained retirement; VirtIO configuration/fatal IRQ |
| Flush | Production flush success in emulation, command error handling shares the same submit/completion paths; all four backends include explicit flush fault cases |
| Reset / teardown failure | Existing native release/quarantine suites plus write-specific NVMe reset uncertainty, AHCI engine/IRQ teardown failure and VirtIO reset/release failure; USB BOT reset failure plus existing xHCI containment tests |
| DMA uncertainty | No release before quiescence; quarantined allocation accounting and unchanged command counts after offline rejection |

Host mocks execute production driver code and advance completion only when the
calling thread blocks; polling completion cannot satisfy these tests. QEMU
readback/hash tests independently verify real emulated DMA and byte contents.
These tests do not reproduce electrical power failure on physical hardware.

## Validation results

The initial BIOS and UEFI 512-byte four-backend coexistence tests passed production
write/readback/restoration and all four full-image SHA256 comparisons. The final
512/4096-byte, BIOS/UEFI, default/forced-INTx matrix (AHCI uses 512-byte sectors in QEMU; 4096-byte AHCI is validated by the production host harness) and prior-regression completion
are recorded in the final validation ledger below.

| Validation | Result |
| --- | --- |
| Generic write bounds/capability/retention/translation contracts | PASS |
| NVMe read lifecycle and write/flush fault harness | PASS |
| AHCI 180 read lifecycle cases, diagnostics/link recovery, write/flush faults, physical identity policy | PASS |
| USB descriptors/BOT/SCSI and xHCI lifecycle/containment, write/flush faults | PASS |
| VirtIO 270 read lifecycle cases and write/flush fault harness | PASS |
| Phase 7A | PASS: 16 BIOS/UEFI read cases, 512/4096, default/INTx, multi-controller/namespaces |
| Phase 7B | PASS: 10 FAT32 shell/corruption cases; VFS/syscall recovery at 64/128/256 MiB |
| Phase 7C.1 | PASS: full existing AHCI read/normal-shell/raw-UEFI matrix with zero disk writes |
| Phase 7C.2 | PASS: 14 USB storage cases plus raw USB UEFI; keyboard/xHCI and disconnect/replug; zero disk writes |
| Phase 7C.3 | PASS: 16 lifecycle + 14 shell cases, exact teardown, zero disk writes |
| PCI IRQ host regressions | PASS: MSI-X page crossing, dual dispatch, rollback and vector recovery |
| Phase 6B.2 PCI hardware regressions | PASS: ECAM/legacy, BIOS/UEFI, 64/128/256 MiB; dual-controller actual completion dispatch, MSI and INTx |
| Phase 7D coexistence | PASS: 8 BIOS/UEFI � default/INTx � 512/4096 cases, each with all four backends |
| Flush in final writable matrix | PASS: NVMe, AHCI, USB and VirtIO all executed real flush commands |
| Full-image restoration | PASS: 32 before/after SHA256 pairs match |
| Ordinary final build | PASS; destructive test entry points compiled out |
| Physical Patriot Burst | NOT RUN; pending hardware acceptance |

QEMU's IDE device rejects a 4096-byte logical sector size because its required
512-byte discard granularity conflicts with logical-sector alignment. AHCI stays
at 512 bytes in both mixed QEMU sector cases; the other three devices use the
requested 512/4096 sizes. AHCI's 4096-byte production transport is tested in the
native simulated-hardware harness. No discard command is enabled by the fixture
property. USB uses MSI-X in the writable matrix; NVMe/AHCI/VirtIO additionally run
forced INTx. Native harnesses cover their other supported interrupt modes.

The USB fallback support probe is a cache synchronization command with no data
transfer, not a media write. It can occur on an ordinary writable USB unit when
the optional opcode-report command is unavailable. Read-only fixtures receive no
such probe, and ordinary boots issue no WRITE command. QEMU implements
SYNCHRONIZE CACHE by calling its backing block flush operation; see the
[primary QEMU implementation](https://raw.githubusercontent.com/qemu/qemu/master/hw/scsi/scsi-disk.c).

Evidence lives under `build/verification/phase7d`, with readable execution logs in
`build/phase7d-*-regressions.log` and `build/phase7d-writable-matrix.log`.

## Final physical acceptance artifact (2026-10-07, identity hardening)

A separate identity-only image is now available to collect the missing hardware
identifiers: see [read-only physical storage identity](physical-storage-identity.md).
It removes write/flush paths from the linked kernel entirely and submits only ATA
IDENTIFY. This replaces use of the write-capable discovery image for identity
collection; the separately pinned write acceptance process remains unchanged.

The refreshed 128 MiB x64 UEFI raw image is:

`build/physical-phase7d/seyrix-patriot-burst-write-acceptance-uefi.img`

SHA256: `EDA05B76643AEDCFAE77C00F826DC50B6FBE4BE14187C28FB7847BC995BD06CF`.
This replaces the earlier automatic-start image. Its adjacent `manifest.json`
records `automaticStart: false` and `identityPinned: false`: actual Patriot
serial, WWN availability, and stable controller/port policy have not been supplied.
**The delivered artifact is discovery-only and cannot write or flush any device.**
Boot it to display the discovered identities. Expected values must then be
provided explicitly to build a hardware-write-enabled version. No placeholder or
QEMU identifier is embedded in the delivered hardware artifact.

Safe discovery-image build:

```powershell
.\scripts\New-PhysicalStorageWriteImage.ps1 -Confirmation 'PATRIOT BURST DESTRUCTIVE WRITE TEST'
```

To pin the hardware identity, additionally supply `-Serial` with the exact ATA
serial, `-Wwn` with `0x` and 16 hexadecimal digits, and `-Controller` with the exact
PCI `ssss:bb:dd.f` address plus `-Port` (0..31). When ATA does not advertise a WWN,
explicitly use `-Wwn absent`; this rejects a device that does advertise one. If
controller/port placement is explicitly confirmed unstable, use
`-Controller unstable` and omit `-Port`; exact model/serial/WWN/geometry still
apply. Omitting these values never relaxes identity checks: it disables testing.
The legacy optional `-Target sataN` is ignored for authorization.

This is normal UEFI startup (`Test=Normal`, `BootCheckpoint=0`) in isolated
physical mode. There is no destructive shell command and no automatic start.
A uniquely matched candidate gets a banner with full identity, current name,
capacity, sector size, reserved LBAs, and protected devices. The user must type
exactly `PATRIOT BURST DESTRUCTIVE WRITE TEST` and Enter. A wrong phrase aborts;
no phrase leaves the test disarmed indefinitely. Pre-prompt queued input is
cleared. Both PS/2 and xHCI USB keyboard input are supported. No registered
non-target device receives a WRITE or FLUSH command. All driver GPT scans are
compiled out, with a second guard on `gpt_scan`; FAT32 remains read-only and is
not mounted on discovered devices. Firmware/UEFI boot-loader reads of the boot
image happen before kernel physical mode and are outside this kernel policy.

Only LBA 468861000..468861031 is written: save 16384 original bytes, write
patterns A/B via generic block_write -> AHCI, execute real FLUSH CACHE EXT after
each pattern, normal block_read, byte comparison, restore original bytes, flush,
normal read, exact comparison. PASS requires complete restoration:
`PHYSICAL WRITE TEST PASS -- ORIGINAL DATA RESTORED`.
The boot-image tool constructs GPT/FAT32 only inside its regular output file;
it never formats an attached physical disk.

Every test failure reports its stage/result, RAM snapshot availability, write
request/restoration state, and the first mismatching byte where applicable.
BLOCK_WRITE_UNKNOWN is printed as WRITE OUTCOME UNKNOWN and halts immediately
without retries, compensating writes, or further flushes. The guard is disarmed.
A saved original snapshot is volatile; rebooting after a stop does not establish
restoration. A successfully accepted restore write still needs successful flush
and exact readback before PASS.

Focused validation:

- AHCI host suite: PASS, including exact serial matching, WWN ATA word ordering,
  availability/mismatch checks, model/geometry/sector-size/flush rejection, and
  production write/flush failure and DMA ownership tests.
- Physical block guard host suite: PASS, including no commands while disarmed,
  protected-device rejection, scratch first/last and outside-range rejection,
  partition rejection, retention requirement, and disarming.
- Generic block/GPT host regressions: PASS.
- Interactive UEFI QEMU: PASS for accepted/restored target, renamed `sata0`, no
  confirmation, wrong phrase, wrong serial, wrong/missing WWN, wrong port, wrong
  controller, wrong model, wrong capacity, duplicated identity, and injected
  write failure (unknown outcome; no subsequent flush/retry).
- Successful cases issue exactly three 16 KiB writes and three flushes. Before
  keyboard confirmation every target/protected write and flush count is zero.
  Protected Toshiba/AHCI, Windows/NVMe, VirtIO, and boot USB write/flush counts
  remain zero afterward. All target logical contents compare identical to the
  original, and protected fixture hashes remain unchanged.
- QEMU IDE supports 512-byte sectors only; the physical 4096-byte identity
  mismatch is covered by the host identity suite.

Evidence is under `build/verification/physical-phase7d`: serial logs and QMP
block-stat JSON. `tests/PhysicalStorageWriteQemu.ps1` builds its synthetic pinned
fixture image there, separately from the safe delivered image. Discovery-only
boot of the actual delivered artifact also refuses all writes/flushes.
**Physical hardware acceptance remains NOT RUN.**

## Unsupported operations (unchanged)

Writable FAT32; file/directory creation; rename/delete/truncate; filesystem
cache/writeback; journaling; installer; swap; SeyrixFS; TRIM/discard/UNMAP;
write-zeroes; FORMAT UNIT; secure erase; destructive vendor commands; networking;
audio; GUI. No generic raw write interface is exposed to userspace. Devices whose
flush support cannot be positively established report flush unavailable. No
automatic write retries, persistence claims from write completion, or physical
acceptance claim are made.
