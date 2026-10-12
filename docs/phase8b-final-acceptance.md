# Phase 8B final acceptance

Date: 2026-10-11. **Status: COMPLETE for the bounded isolated QEMU scope.**
All seven criteria pass. This does not authorize physical writable filesystems
or claim arbitrary power-loss durability.

| Completion criterion | Status | Evidence |
| --- | --- | --- |
| SXFS v2 format and dynamic allocation | PASS | Versioned metadata, validated sector chains and sector COW |
| At least 1 MiB files and 256 objects | PASS | Exact 1 MiB host/native data; 511 host objects and 256 named guest files |
| Nested directories and enumeration | PASS | Four guest levels, native readdir, high parent indices in VFS host |
| Reclamation and truncation | PASS | Full data allocation, delete/truncate reuse; zero-filled extensions and append |
| Interrupted commits recover committed state | PASS | 27 failure cuts; host data/metadata fallback and separate crafted QEMU recovery |
| Kernel/VFS and separate-QEMU persistence | PASS | Different process IDs, clean shutdown, matching exact bytes/size/checksum and image hash |
| Regressions and physical protection | PASS | Full Phase8A suite, FAT32/storage/physical guards, scheduler/process/syscalls, shell and BIOS/UEFI power; both ordinary profile rejections; protected hashes unchanged |

Authoritative machine-readable isolated evidence is in
`build/verification/phase8b/results.json` and `host-results.json`. Exact limits,
format policy and recovery semantics are in [the design](phase8b-filesystem-design.md).
[The report](phase8b-report.md) records implementation, test scope and limitations.

No skipped check counts as PASS. No physical writable mount or physical power-loss
safety is claimed. V1 remains separately buildable and v2 rejects it without
migration. Normal builds exclude SXFS and remain protected.

## Executed commands and scope

Both commands exited 0:

```powershell
./tests/Phase8A.ps1
./tests/Phase8B.ps1 -SkipRegression
```

Full regressions ran separately through Phase8A with no skip flag. The final v2
run intentionally skipped their repetition, then executed v2 host, real adapter,
kernel build, writer/reader/recovery/negative guests and ordinary-kernel protection.
The transcripts are `build/verification/phase8a/suite.log` and
`build/verification/phase8b/suite.log`. No omitted test counts as a PASS.

Host acceptance verifies 511 non-root objects, a 1 MiB binary file, cross-sector
updates, zero-filled gaps, append, truncate, full allocation/reuse, bounds and
repeated remount. It tests 27 before/after/partial write/flush cuts, five separate
mount-read failures, sync/unmount failure, corruption/ownership/generation rules,
older-bank recovery and generation exhaustion. Adapter acceptance tests 14
poisoned write/flush cuts, stale vnodes, active handles, live sizes, IRQ/power
exclusion, claim lifetime, aliases and directory parent indices above 255.

Guest acceptance verifies every byte and the native checksum of a 1 MiB file,
256 named empty files, four directory levels, enumeration, append/truncate/delete,
pointer checks and remount. Shell testing independently checks a 1537-byte file.
Writer PID 30304 and reader PID 32912 are distinct; checksum 1332026821 matches.
Reader neither formats nor changes the volume. Crafted interrupted-header and
damaged-metadata guests recover the prior committed state without image changes.
Wrong GET_ID, old GET_ID, wrong PCI slot, wrong sector size, wrong capacity, v1
magic and unrecoverable two-bank corruption are rejected without image changes.

```text
Writer/reader disk SHA256:
5739ce7f1d1d0354083639b321473aff50fe8a583fdced811232cc9e4bdeab61
Tested isolated ISO SHA256:
be37c48544abaebabeba374152fff0c76a5e44594f8dbad632166c1e65a65d38
Each protected SATA/NVMe/USB/alternate-VirtIO image SHA256 (unchanged):
080acf35a507ac9849cfcba47dc2ad83e01b75663a516279c8b9d243b719643e
```

`build/verification/phase8b/` retains disk images, command arrays, guest serial
and stderr logs, `results.json`, `host-results.json`, `suite.log` and tested
ELF/ISO/initramfs artifacts. `production-protection/` retains the ordinary guest
and five unchanged disk hashes. The ordinary kernel was restored; its link map
contains no SXFS core/adapter entry points. `git diff --check` passes.

Recovery evidence uses deterministic host faults and crafted QEMU images.
Live driver interruption, host electrical power loss and physical media writes
were not executed. COW needs free headroom, file size is capped at 1 MiB, and
every metadata transaction rewrites 448 sectors. Shared data damage can invalidate
both banks. Checksums are noncryptographic. These limits do not reduce any stated
Phase8B target. Work stops before Phase8C or broader desktop/network/package work.
