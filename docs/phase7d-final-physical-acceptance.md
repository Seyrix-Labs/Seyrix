# Phase 7D final physical SATA acceptance candidate

2026-10-11 follow-up: the current-source candidate, hash, regression results and
operator procedure are in [the final readiness review](phase7d-final-readiness-review.md).
The 20261010 image and results below are preserved historical evidence; use the
new review's exact image for both manual stages. Physical write and reboot
persistence remain PENDING.

2026-10-10. This session built and tested a candidate. It did not flash a USB,
access a physical disk through a raw-disk interface, or execute physical writes.

| Acceptance evidence | Status |
| --- | --- |
| QEMU validation of the exact packaged UEFI image | PASS: 25 cases |
| Physical identity verification | Previously PASS, from the supplied physical diagnostic evidence |
| Physical write/flush acceptance | PENDING |
| Physical reboot persistence | PENDING |

The new harness uses `SEYRIX_PHYSICAL_ACCEPTANCE`, not the fenced legacy
`PhysicalStorageWriteTest` path. Production ATA serial normalization, identity
predicates, AHCI write/flush completion, unknown-outcome classification and DMA
retention remain in use. Ordinary filesystem policy is unchanged.

## Delivered artifact

Absolute Windows image path:

```text
build/physical-phase7d-acceptance-20261010-120609/seyrix-phase7d-acceptance-uefi.img
```

SHA-256:

```text
34E522796C402938D61CD81AB985BAD5EDFF15C93B81B4B1F7289A6D34459566
```

The image is 134217728 bytes: raw GPT/FAT32 ESP, x64 UEFI removable-media boot.
Adjacent files include `manifest.json`, `compiled-profile.h`, `kernel.map`,
`compiled-source-hashes.json`, `logical-readback.json`, the complete `source`
snapshot, QEMU logs/screenshots/block statistics and COM1/no-COM1 boot evidence.
`scratch-gpt-audit.json` and `validation-results.json` summarize the audit and gates.

The immutable profile is `7D-20261010-A1`, test `sata-persist-01`. It requires
AHCI/SATA, model `Patriot Burst`, serial `7FEF070A0C0800285881`, PCI
`0000:02:00.1`, port 4, 468862128 sectors of 512 bytes, no advertised WWN,
FLUSH CACHE EXT and exactly one match. There are no identity/range overrides.
The sole destructive interval is 468861000..468861031: 32 sectors, 16384 bytes.
Windows NVMe, Toshiba and the boot USB cannot receive write or flush commands.

## Inspection findings and resolved blockers

The prior read-only diagnostic already supplied the exact production predicates,
primary/backup GPT audit, bounded signature sampling, early console startup,
progress, dirty-cell rendering, scrollback and keyboard review. The prior
ownership report deliberately stopped at PENDING, and the legacy writer lacked
the required ownership gate, fresh runtime binding and persistence verifier.

This candidate adds only a compiled disposable-test profile, isolated harness,
fresh two-stage interaction, current PCI/port rediscovery and ATA IDENTIFY,
repeated layout/state/handle checks, bounded pattern engine and read-only
verification. No manifest parser, network trust, signatures, expiration system,
disk-management interface or filesystem write policy was introduced.

Before either confirmation, after the final confirmation, and before each write,
the harness rescans AHCI PCI devices and implemented ports, rejects unknown/new,
changed, missing or offline SATA inventory, reissues ATA IDENTIFY, compares current
identity with the registered identity, requires one exact target and the retained
block pointer plus registry ID, and revalidates both GPTs and scratch bounds.
Controller/port/topology, geometry, WWN, flush capability and online state must pass.
The generic block guard and AHCI command submission independently enforce the
same retained target and fixed write interval. Failed rechecks stop the run.

## Scratch and GPT audit

The prior supplied physical report establishes structural GPT PASS, consistent
with partitions 2048..2099199 and 2099200..468858879. This session did not recapture
physical GPT sectors or signature evidence. The candidate must revalidate them on
the actual boot; prior evidence never substitutes for its current gates.

Both reciprocal GPT header CRCs, disk GUID/usable bounds, array geometry,
both array CRCs and byte equality, partition GUIDs/bounds/nonoverlap and scratch
exclusion are required. Missing, corrupt, inconsistent, unsupported or overlapping
GPT rejects. Actual array placement is checked; conventional locations are not
assumed. Subtraction-based device and scratch bounds avoid arithmetic overflow.

Existing samples cover scratch, first 16 sectors, last 256 sectors and first eight
sectors of each partition. An additional contiguous 16384-byte scratch read detects
recognized signatures crossing sector boundaries. Any scratch filesystem/RAID/LVM
signature or orphan `EFI PART` marker rejects; RAID/LVM signatures anywhere in the
sampled disk also reject because they can claim whole-device ownership. Filesystem
signatures in excluded partitions do not by themselves authorize or forbid scratch.

Unknown historical ownership, including nonzero scratch data, is allowed only by
the explicitly acknowledged disposable profile after structural clearance.
Recognized protected structures still reject. Signature scanning is bounded and
not exhaustive; it cannot certify absence of vendor or unsupported metadata.

QEMU audit fixtures cover clear/unknown scratch, missing/overlapping/corrupt/
mismatched GPT, filesystem/RAID/LVM signatures, orphan GPT and cross-sector
signatures. Independent post-test reads compare both GPT headers/arrays against
their original fixture bytes and verify adjacent sectors 468860999 and 468861032.
These are virtual evidence, not a new physical scratch audit.

## Physical write/flush/readback procedure

1. Review this report and the adjacent manifest/profile. Verify the image using
   `Get-FileHash -LiteralPath '<absolute image path above>' -Algorithm SHA256`.
2. In a separate user-operated step, image a correctly selected spare USB, verify
   its readback, and select its x64 UEFI boot entry. This session has not done this.
3. Observe the early console and AHCI/keyboard progress. Require the displayed
   exact Patriot identity and interval, current fresh-identity/GPT/state/bounds
   PASS and no signature rejection. Any failure or black screen stops acceptance.
4. Boot initially performs a read-only pattern check and remains disarmed. The
   first expected CRC32 is **4206767372**. A first-run mismatch is expected if the
   test pattern has never been written; it is not write acceptance.
5. To prepare a write run, type the exact currently displayed line:
   `PREPARE DISPOSABLE 7D-20261010-A1 <16 lowercase hexadecimal challenge digits>`
   and press Enter. The challenge is displayed on that boot; do not copy a token
   from a previous run or this report.
6. After the next fresh audit and the displayed acknowledgement of unknown
   historical ownership, review the target and overwrite interval again. Type
   `OVERWRITE DISPOSABLE 7D-20261010-A1 <new displayed 16-digit challenge>` and
   press Enter. This second challenge differs from the preparation stage.
7. The final identity/layout/handle check runs before arming. The engine reads all
   32 original sectors and records their CRC32, then executes the table below.
   Every write must complete, every FLUSH CACHE EXT must complete, and every
   subsequent byte must match. The original RAM snapshot is diagnostic only.
8. Record all results and the final
   `IMMEDIATE WRITE/FLUSH/READBACK PASS; REBOOT PERSISTENCE PENDING; NO RESTORATION`.
   This is immediate acceptance only. Page Up/Page Down/End retain the report
   for review; IRQ-enabled idle continues after the bootstrap blocks.

| Transfer | First LBA | Sectors | Bytes |
| --- | ---: | ---: | ---: |
| First boundary | 468861000 | 1 | 512 |
| Last boundary | 468861031 | 1 | 512 |
| Two sectors | 468861001 | 2 | 1024 |
| Three sectors | 468861027 | 3 | 1536 |
| Eight sectors | 468861008 | 8 | 4096 |
| Complete final pattern | 468861000 | 32 | 16384 |

There are six writes totaling 24064 bytes and six real flushes; every byte remains
inside the fixed 16384-byte window. The pattern uses deterministic ASCII hex
derived from the immutable build/test identifiers and byte offset. Expected
full-pattern SHA-256 is
`C34D49452C1BDBFFC1D30EA624305BF0B20568807F95891E827383CDCED66AB9`.

Input is discarded before each prompt and when leaving it. Challenges incorporate
the current cycle counter and boot ticks; this is interaction freshness, not a
cryptographic authorization service. No default option exists. Enter alone,
`CANCEL` followed by Enter, wrong tokens and invalid sequences reject. No input
leaves the image disarmed indefinitely. Cancelling either stage before execution
issues zero writes/flushes; a rejected run cannot be rearmed without rebooting.

Statuses use the block-result enumeration: OK=0, INVALID=1, RANGE=2,
UNSUPPORTED=3, BUSY=4, IO=5, TIMEOUT=6, WRITE_UNKNOWN=7, OFFLINE=8. Any error,
mismatch, disappearance, reset, timeout or uncertain write/flush stops subsequent
destructive operations and disarms. Do not interpret an error as proof nothing
changed. There is no automatic retry or restoration, including after uncertainty.

## Separate reboot-persistence procedure

1. Only after recording an unambiguous immediate PASS, power down/reboot and boot
   the **same reviewed image**. Keep its profile and SHA-256 unchanged.
2. Do not type either preparation or overwrite phrase. The default path reidentifies
   the same unique drive, rechecks layout/state and reads the exact 32 sectors.
3. Require `read-only verification status: 0`, expected/observed CRC32 4206767372,
   all 16384 bytes matching, and `READ-ONLY PATTERN MATCH`. The expected pattern is
   independently reconstructed from the compiled profile; no volatile first-run
   snapshot or automatically rewritten sectors are used.
4. Record that this is a separate boot after the recorded successful write run.
   Only that combined evidence establishes physical reboot persistence. A match
   during the writing boot, or without the prior success record, does not.
5. Leave the preparation prompt untouched and power down after capturing the
   report. Reboot verification performs no writes or flushes. No restoration
   is included, so this measures test-pattern persistence, not restored originals.

## Automated results and reproduction

PASS: `tests/Phase7D.ps1 -SkipPriorRegressions`: production host transports and
eight BIOS/UEFI × default/INTx × 512/4096 four-backend cases, with 32 matching
full-image restoration hash pairs. AHCI remains 512-byte in QEMU; native host
tests cover 4096-byte transport and identity rejection.

PASS: `tests/ConsoleReadOnlyRegression.ps1`: storage/FAT32, AHCI/NVMe/USB/VirtIO,
PCI/ACPI/routing/IRQ/DMA/resource recovery, console/framebuffer, keyboard/hub/
hotplug, BIOS/UEFI shell and selected lifecycle regressions. The entire recursive
Phase 7A/B/C chain was not rerun through Phase7D; this separate applicable
read-only suite covers the surrounding startup and storage behavior.

PASS: isolated engine and actual acceptance AHCI host suites: identity/topology/
WWN/geometry/offline/duplicate/handle changes, disarmed and protected writes,
bounds, direct AHCI submission guards, current IDENTIFY, failed rechecks,
readback mismatch, uncertain write/flush, IRQ timeout, no retries and persistence.
Existing production AHCI tests additionally cover DMA/IRQ allocation failures,
completion faults, teardown/quarantine and retained ownership. GPT parsing and
metadata sampling use their existing real-code host suite; the acceptance AHCI
unit suite mocks those reads to isolate its gates.

PASS: 25 packaged-image QEMU cases: accepted, USB keyboard, no confirmation,
Enter, cancel, invalid input, stale input, final cancel, wrong serial/WWN/port/
controller/capacity/model, duplicate identity, absent/overlap/corrupt/mismatched
GPT, known signatures, orphan GPT, cross-sector signatures, disposable unknown
content, write error and flush error. Accepted/USB/unknown cases perform a
separate QEMU boot with zero verification writes/flushes. Protected Toshiba,
Windows NVMe, duplicate fixtures and boot-image hashes remain unchanged.

PASS: packaged COM1 and no-COM1 boots: RAM checkpoint evidence, no artificial
delays, visible ordinary glyphs, scrollback, safe Enter rejection, ignored input
after rejection, IRQ-enabled HLT and zero write/flush counts. Package inspection
also validates GPT/FAT32 boot files and corruption negative controls. Legacy
writer and new acceptance isolation-fence tests pass before compilation/I/O.

Rebuild and validate only disposable virtual disks with:

```powershell
& '.\scripts\New-PhysicalAcceptanceImage.ps1'
```

The generator takes a source snapshot, runs focused host/package gates, tests
the exact output image in all 25 QEMU cases, checks COM1/no-COM1 visibility and
independently reads virtual scratch/GPT bytes. It accepts no physical device
path. New builds have their own artifact paths and SHA-256 values.

## Residual limits

Physical startup's prior black-screen cause remains unconfirmed. This image
retains the working progress-enabled diagnostic architecture, but QEMU cannot
prove target-PC boot reliability. The current physical GPT/signature audit and
physical write/reboot runs remain outstanding user-operated steps.

Device-reported flush completion and an ordinary reboot do not prove electrical
power-loss behavior, faulty firmware behavior or immunity to flash-controller
remapping failures. Signature sampling cannot recognize every storage format or
historical owner; the explicit disposable policy intentionally accepts otherwise
structurally clear unknown content. No restore is promised. A transport stop may
leave partial patterns in the interval, and the original snapshot is lost on
reboot. Fresh challenges do not defend against a malicious user controlling the
keyboard or firmware. The image is a narrow acceptance test, not a general disk
authorization or recovery system.

Work stops at the verified candidate. Physical acceptance is not claimed.
