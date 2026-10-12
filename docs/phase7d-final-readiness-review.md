# Phase 7D final physical storage readiness review

2026-10-11. Baseline: `17aa95e` (`docs: record phase 7f physical boot acceptance`),
initially clean working tree. This review accesses repository files and disposable
virtual disks only. No USB flashing, raw physical disk access, repartitioning,
physical write, or filesystem development was performed.

## Decision and physical status

**GO for the narrowly scoped, manual acceptance procedure below, conditional on
the operator verifying the exact artifact and live gates.**
**NO-GO for declaring Phase 7D physically complete:** physical write/flush/readback
and separate physical reboot-persistence evidence are still **PENDING**.
Any identity, layout, ownership, input, transport or image discrepancy is NO-GO;
do not bypass a rejection or retry an uncertain write.

| Final acceptance category | Status |
| --- | --- |
| Automated verification | **PASS** after the two documented link fixes |
| Physical write/flush/readback acceptance | **PENDING** |
| Physical reboot persistence | **PENDING** |

Prior physical identity/GPT evidence is recorded in the existing Phase 7D report.
It does not replace a live audit on this boot. No operator-provided physical write
or reboot-persistence result is available. Phase 7E reboot/shutdown confirmation
and Phase 7F's user-confirmed 20 successful physical boots are separate evidence;
they do not prove physical storage persistence. Phase 7F's per-cycle keyboard,
`power status` and power-operation evidence remain unverified.

## Implementation audit

Read all six requested reports and inspected the implementation and test fixtures:
`ahci.c`, `ahci_model.c`, `block.c`, `gpt.c`, `physical_acceptance.c`,
`physical_acceptance_ahci.inc`, `physical_acceptance.h`, `tty.c`, the build/image
scripts, native acceptance/transport fixtures and QEMU acceptance/power/boot suites.

| Requirement | Implementation and evidence |
| --- | --- |
| Exact immutable target | Compiled profile `7D-20261010-A1` / `sata-persist-01`: AHCI/SATA, model `Patriot Burst`, serial `7FEF070A0C0800285881`, PCI `0000:02:00.1`, port 4, 468862128 sectors x 512 bytes, WWN absent, FLUSH CACHE EXT required. No runtime overrides. Duplicate identity counting is independent of pinned port, so a duplicate elsewhere rejects. |
| Protected disks | Isolated image omits NVMe, VirtIO and USB BOT storage drivers. AHCI submission permits non-IDENTIFY commands only for the unique exact target. Toshiba, Windows NVMe, duplicate fixtures and boot media receive zero destructive commands in QEMU. Firmware boot-image reads precede this kernel policy. |
| Fresh identity | PCI/implemented-port inventory and current ATA IDENTIFY revalidated before prompts, after final confirmation and before every write; changed/missing/new/offline inventory rejects. Retained block pointer and registry ID must still match. |
| Scratch boundaries | Sole interval 468861000..468861031 (32 sectors, 16384 bytes); subtraction-based bounds in engine, block guard and direct AHCI submission. Partition handles and other roots cannot use the grant. |
| GPT structural clearance | Protective MBR; reciprocal primary/backup headers and CRCs; matching disk GUID/usable bounds/array geometry; both array CRCs and byte equality; actual array placement; partition GUIDs, bounds, nonoverlap and scratch exclusion. Unsupported/corrupt/missing/overlapping layouts reject. |
| Ownership authorization | One-purpose compiled disposable grant plus fresh two-stage manual acknowledgement. Recognized contiguous scratch FS/RAID/LVM/orphan GPT signatures reject; sampled whole-device RAID/LVM signatures reject. Structurally clear unknown content requires explicit disposable acknowledgement; zero bytes do not establish ownership. |
| AHCI completion | WRITE DMA EXT `0x35`, real FLUSH CACHE EXT `0xEA` with zero PRDT/data, IRQ-driven completion, exact byte count, task-file/FIS/link/controller checks. Advertised flush support required; write completion alone is not durability. |
| Readback | Six bounded writes, six flushes, exact byte comparisons after each; final deterministic full-window pattern. Original RAM snapshot is diagnostic only; no restoration. |
| Reboot verifier | Default disarmed boot reconstructs the pattern independently and only reads it. Separate virtual process loses volatile state; zero writes/flushes required. Physical persistence needs separate-boot operator evidence after recorded immediate PASS. |
| Error/timeout/DMA | Submitted failures become WRITE_UNKNOWN; no replay. Engine stops on any write/flush/readback/recheck failure and disarms. Port/controller failure retains DMA; cleanup releases only after quiescence proof, otherwise quarantines. Host fixtures cover IRQ timeout, faults, no retry and ownership retention. |
| Normal system | Ordinary build has no acceptance entry point; filesystem remains read-only. Normal power/boot/keyboard/shell regressions are run separately. |

The older writable-block and scratch-ownership reports describe the legacy writer
and earlier PENDING diagnostic. They are chronological records, superseded for
this workflow by the final physical acceptance specification. The legacy writer
is still refused before compilation/I/O. The draft JSON is not a runtime grant;
the current manifest is provenance for the compiled disposable profile, not a
parsed authorization service. No unrestricted disk writer was introduced.

## Previous evidence and fixes

The old isolated image remains hash-valid:
`build/physical-phase7d-acceptance-20261010-120609/seyrix-phase7d-acceptance-uefi.img`,
SHA-256 `34E522796C402938D61CD81AB985BAD5EDFF15C93B81B4B1F7289A6D34459566`.
Its QEMU PASS applies to that snapshot. Subsequent Phase 7E/7F changes to AHCI,
block synchronization, power, boot and console code make that image insufficient
as current-source proof. The acceptance engine, profile, GPT parser and acceptance
AHCI harness are unchanged in content (some snapshot hash differences are CRLF).
A new isolated candidate was therefore required; the old candidate is preserved.

Two reproduced build defects were fixed without changing write authorization:

1. `PhysicalAcceptanceHost.ps1` failed to link `arch_irq_save/arch_irq_restore`
   after block synchronization was added. `physical_block_host.c` now provides
   single-threaded IRQ-state stubs, like the existing transport fixtures.
2. The isolated kernel failed to link `nvme_shutdown/virtio_block_shutdown` after
   the power coordinator was added. `power.c` now excludes calls to omitted
   drivers under the existing identity build condition, including xHCI in a
   pure identity-only image. The ordinary power path is unchanged.

The failed attempts are preserved in `build/verification/phase7d-final-review/`
as `acceptance-build.log` and `acceptance-build-retry.log`; neither produced an
approved image. The successful candidate uses the final corrected source snapshot.

## Automated verification

| Exact PowerShell command (repository root) | Result |
| --- | --- |
| `& './scripts/New-PhysicalAcceptanceImage.ps1'` | PASS after the two link fixes; successful invocation exited 0. 25 exact packaged-image QEMU cases; three successful cases each followed by a separate read-only virtual reboot. Six writes/24064 bytes/six flushes on successful first boots; zero destructive operations before confirmation, on rejection and on verification boots. Protected hashes unchanged. COM1/no-COM1 review/navigation/IRQ-enabled idle and package corruption controls PASS. Independent full scratch, neighboring sectors and both GPT headers/arrays PASS. |
| `& './tests/Phase7D.ps1' -SkipPriorRegressions` | PASS: production host transports and eight BIOS/UEFI x default/INTx x 512/4096 four-backend cases; 32 full-image restoration SHA-256 pairs match. AHCI is 512 bytes in QEMU; native transport tests cover 4096 bytes. |
| `& './tests/Phase7E.ps1'` | PASS: FADT/GAS/S5 parsing, power synchronization failure/timeout/refusal host tests, BIOS/UEFI QMP RESET/SHUTDOWN events, firmware-setup refusal, UEFI four-backend clean writable inventory. |
| `& './tests/Phase7F.ps1' -Iterations 2` | PASS: 20 production boots/0 failures plus 7 fault boots/0 failures. BIOS 64/128/256/512 MiB, UEFI 128/256/512 MiB, absent/separate/combined storage/USB, packaged IMG with/without COM1, shell stdin and keyboard-driven `power status`, missing framebuffer and six xHCI failures. Zero writes/flushes and unchanged media hashes. ELF/initramfs/USB package checks PASS. |
| `& './tests/ConsoleReadOnlyRegression.ps1'` | PASS: production block/GPT/FAT32, four storage backends, IRQ/DMA/resource recovery, PCI/ACPI/routing, BIOS/UEFI shell, USB keyboard/hub/hotplug, 4096-byte fixtures and selected lifecycle cases. Destructive Phase 7D workload is not invoked by this suite. |
| `& './tests/PhysicalOwnershipFence.ps1'` | PASS: missing authorization, exact legacy confirmation and wrong identity refuse legacy builds before compilation/I/O. |
| `& './tests/SerialBootHost.ps1'` | PASS: delayed/absent/stuck/disappearing UART and failure-latch cases. |
| `& './scripts/Build.ps1' -Regression -BootCheckpoint 0; & './scripts/New-Image.ps1'; & './tests/Smoke.ps1' -MemoryMiB 128` | PASS: existing serial/HLT/IRQ smoke assertions and scheduler contracts, including 30000 cooperative iterations, blocking/wake/stale IDs, 100 reap cycles, asynchronous register preservation, idle wake, PIT preemption and nested preemption disable. Measured 3220 stress ticks and 801 preemptive switches. Existing Phase 4/5A/5B assertions also passed. |
| `& './scripts/Build.ps1' -BootCheckpoint 0; & './scripts/New-Image.ps1'; & './scripts/New-UsbImage.ps1'` | PASS: ordinary production artifacts restored in the final cleanup block; no physical media I/O. |

The image generator ran these exact focused commands against its isolated
`$stage` source directory before building/packaging:

```powershell
& "$stage/tests/PhysicalAcceptanceHost.ps1"
& "$stage/tests/AhciAcceptanceHost.ps1"
& "$stage/tests/PhysicalAcceptanceFence.ps1"
& "$stage/tests/ConsoleHost.ps1"
& "$stage/tests/FramebufferLayout.ps1"
& "$stage/tests/AhciHost.ps1"
& "$stage/tests/StorageHost.ps1"
& "$stage/tests/PartitionPreflightHost.ps1"
& "$stage/scripts/Build.ps1" -PhysicalAcceptance -BootCheckpoint 0 -PhysicalBootTrace
& "$stage/scripts/New-UsbImage.ps1"
& "$stage/tests/Inspect-UsbImage.ps1" -NegativeControls
& "$stage/tests/PhysicalAcceptanceQemu.ps1" -ArtifactDirectory $destination
```

All passed. Acceptance AHCI native fixtures execute actual fresh IDENTIFY and
submission guards but stub GPT sampling; the independent StorageHost fixture
executes actual GPT/metadata reads. The engine fixture uses simulated callbacks;
packaged QEMU and independent offline byte reads supply integration proof.

Logs: `build/verification/phase7d-final-review/acceptance-build-final.log` and
`regressions.log`. Detailed JSON evidence: the current candidate's
`verification/results.json`, `logical-readback.json`, `verification-boot-*/results.json`,
`build/verification/phase7d/*-results.json` and
`build/verification/phase7f/{production,no-framebuffer,usb-*}/results.json`.
Surrounding logs: `build/verification/phase7d-final-review/surrounding-regressions.log`
and `build/verification/console/read-only-regressions.{log,json}`.
Scheduler transcript: `build/verification/phase7d-final-review/scheduler-serial.log`.
The combined Phase7D/7E/7F invocation and the combined surrounding/scheduler
invocation both exited 0. `artifact-audit.json` verifies the manifest fields,
image size/hash, packaged/current profile hashes, kernel hash and every recorded
kernel source hash against current files. `review-results.json` joins final
suite counts and statuses; historical failed build attempts remain FAIL records.

Skipped: recursive `Phase7D` prior-suite chain and the complete
`Phase7FRegression.ps1`/`Phase7FConsoleRegression.ps1` historical wrappers;
their previous Phase 0-7F evidence is retained, and focused surrounding coverage
is used for these narrow changes. The destructive `Clean.ps1` wrapper is not run
because it deletes preserved acceptance artifacts. UEFI 64 MiB remains outside
the supported test matrix. Physical tests, USB flashing and power-loss testing
are not run. No skipped test is marked PASS.

## Current isolated artifact

Absolute image path:

```text
C:\Users\quake\Desktop\Coding\Seyrix\build\physical-phase7d-acceptance-20261011-005625\seyrix-phase7d-acceptance-uefi.img
```

SHA-256:

```text
5A926019402FE2E8A8F61E30868F604822925E16A77216A148A49B57EBAA245E
```

128 MiB (134217728 bytes), raw GPT/FAT32 ESP, x64 UEFI removable-media boot.
Adjacent `manifest.json`, `compiled-profile.h`, `compiled-source-hashes.json`,
`kernel.map`, source snapshot, QEMU transcripts/screenshots/block statistics and
`logical-readback.json` bind image, profile and evidence. This new path/hash
supersedes the old path/hash for this review; do not mix images between stages.
Build/test identifiers and deterministic pattern remain unchanged.

The immutable transfer sequence is:

| Transfer | First LBA | Sectors | Bytes |
| --- | ---: | ---: | ---: |
| First boundary | 468861000 | 1 | 512 |
| Last boundary | 468861031 | 1 | 512 |
| Two sectors | 468861001 | 2 | 1024 |
| Three sectors | 468861027 | 3 | 1536 |
| Eight sectors | 468861008 | 8 | 4096 |
| Final full pattern | 468861000 | 32 | 16384 |

Each write is followed by one real flush and exact readback; a failed step stops
the sequence. Status codes: OK=0, INVALID=1, RANGE=2, UNSUPPORTED=3, BUSY=4,
IO=5, TIMEOUT=6, WRITE_UNKNOWN=7, OFFLINE=8. Every nonzero code fails acceptance.

## Required manual operator procedure

1. **Verify the file and provenance.** From the repository root:

   ```powershell
   $artifact = 'C:\Users\quake\Desktop\Coding\Seyrix\build\physical-phase7d-acceptance-20261011-005625'
   Get-FileHash -LiteralPath "$artifact\seyrix-phase7d-acceptance-uefi.img" -Algorithm SHA256
   Get-Content -LiteralPath "$artifact\manifest.json"
   Get-Content -LiteralPath "$artifact\compiled-profile.h"
   ```

   Require the exact hash above, manifest validation PASS, fixed profile and
   `bootDisarmed=true`, `automaticStart=false`, `restoration=false`. Keep the
   image/hash, machine/firmware/topology, date, operator and evidence filenames
   in a run log. A host file hash alone does not verify a flashed USB.
   Preserve the complete candidate/evidence directory before any build cleanup;
   generated artifacts are locally untracked.
2. **Boot manually.** Separately prepare a correctly selected spare USB and
   verify its image readback using the operator's established imaging procedure.
   Never select Windows NVMe, Toshiba HDD or Patriot as the boot-image destination.
   Select the x64 UEFI removable-media entry. No flashing is performed by this
   review. A black screen, stalled startup or unusable keyboard is NO-GO.
3. **Check current target/layout.** Require the exact identity above and live
   `Fresh identity, uniqueness, state, GPT, bounds PASS`; capture the partition
   bounds and both signature masks. The scratch interval must be exactly
   468861000..468861031, outside every partition and GPT structure. Earlier
   physical evidence described partitions 2048..2099199 and
   2099200..468858879; investigate any discrepancy instead of overriding gates.
   Missing/duplicate/changed identity, GPT failure or protected signatures stop.
4. **Review destruction.** Only the disposable 240 GB Patriot Burst SSD is
   permitted. The whole 16384-byte window will be overwritten; originals are
   not restored. Unknown historical content is expressly accepted only because
   this identified drive/window is disposable. There are six writes totaling
   24064 bytes (overlapping transfers) and six flushes, all inside the window.
   The initial read-only pattern mismatch is expected on a first run; it is not
   a write-test failure or permission to skip the audit.
5. **Perform both manual confirmations.** Type the exact displayed
   `PREPARE DISPOSABLE 7D-20261010-A1 <current 16-digit lowercase challenge>`
   and Enter. After another fresh audit, review the displayed target, interval
   and ownership acknowledgement, then type the exact displayed
   `OVERWRITE DISPOSABLE 7D-20261010-A1 <new current challenge>` and Enter.
   Use only challenges from this boot/stage. No input stays disarmed; Enter alone,
   CANCEL, wrong/stale input rejects. A rejected run cannot rearm without reboot.
6. **Record immediate results before reboot.** Capture all six write/flush/
   readback statuses (each must be 0), CRCs and byte comparisons, plus the final
   `IMMEDIATE WRITE/FLUSH/READBACK PASS; REBOOT PERSISTENCE PENDING; NO RESTORATION`.
   Page Up/Page Down/End review history. Any nonzero status or mismatch stops
   acceptance; WRITE_UNKNOWN=7 means bytes may already have changed. Do not retry,
   restore or issue further destructive I/O after uncertainty. A generic disarmed
   footer does not replace the detailed operation results.
7. **Reboot manually into the same verified image.** Only after unambiguous
   immediate PASS and preserved evidence, use the machine's manual reboot/power
   procedure. This isolated environment has no shell power command. Record that
   this is a separate boot and recheck the image hash/profile/topology.
8. **Verify persistence read-only.** Do not type either authorization phrase.
   Require fresh live gates again, `read-only verification status: 0`, all 16384
   bytes matching, expected/observed CRC32 **4206767372**, and
   `READ-ONLY PATTERN MATCH`. Pattern SHA-256 is
   `C34D49452C1BDBFFC1D30EA624305BF0B20568807F95891E827383CDCED66AB9`.
   Photograph/capture the report with the separate-boot record. Leave the prompt
   untouched and power down manually. Only the combined operator-provided records
   can change physical write acceptance and physical reboot persistence to PASS.

## Outstanding risks and limits

- Live physical identity, layout/signature gates and both destructive/persistence
  stages remain to be captured on the target machine with this exact image.
- Bounded signature sampling cannot rule out unknown/vendor metadata. Structural
  GPT clearance does not itself prove ownership; the explicit disposable policy
  is essential. No restoration/recovery is promised; partial writes can remain.
- ATA identity is device-reported, not cryptographic. Fresh keyboard challenges
  enforce deliberate interaction, not resistance to malicious firmware/operator.
- Flush completion plus ordinary reboot does not prove electrical power-loss
  durability or faulty SSD firmware behavior.
- The historical intermittent physical black-screen cause is unresolved. The
  successful Phase 7F boot sequence does not prove this new isolated image's
  hardware reliability. Preserve failure diagnostics before reset.
- Timer delivery remains the IRQ timeout source; no independent watchdog was
  added. QEMU and host mocks cannot exhaust physical hardware failure modes.
- `Clean.ps1` removes all build evidence; `Clean-Build.ps1` currently preserves
  only the older 20261010 canonical directory. Neither cleanup was executed.
  Keep this new reviewed directory intact or archive it before using cleanup.

Work stops at the review and automated verification. Physical execution remains
an operator action; filesystem development is not started.
