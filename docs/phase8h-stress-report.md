# Phase 8H existing baseline results

Phase 8H: **PENDING**. Deep Security Scan: **BLOCKED**. These results are
independent preparation using unchanged existing tests, not Stage C completion
or a replacement security scan. No new stress workload or vulnerability
reproducer was introduced.

## Reproduction and evidence

From the original repository root:

```powershell
./tests/Phase8H.ps1 -QemuBaseline
```

This creates a new timestamped evidence directory for every invocation. The
current run is:

`build/verification/phase8h-preparation-20261012-173751-153/`

The runner copies and hashes the source, copies the pinned Limine dependency,
runs existing scripts in `workspace/`, and records all outer logs in the evidence
root. It executes nine host scripts followed by this existing command inside
the copy:

```powershell
./tests/Phase8G.ps1 -Qemu -EvidenceName phase8g-8hbaseline
```

Omitting both mode switches selects the host-only preparation path; that
invocation is not the command used for this report. `-StorageBaseline` selects
the separate storage invocation described below. No mode starts a security scan.

## Completed existing baseline

The outer runner exited **0**, with `baselineStatus:
EXISTING_QEMU_BASELINE_PASS` and `preservation: PASS`. All ten outer steps
exited 0. The inner Phase 8G summary reports `status: PASS`,
`fullRegressionExecuted: true`, all three RAM profiles and no physical storage
activity. These are baseline results only; Phase 8H remains PENDING.

The run lasted from 17:37:51 to 17:50:25 on 2026-10-12 (Europe/Budapest), about
12 minutes 33 seconds including inventory and preservation checks. This is
orchestration wall time, not a performance benchmark.

Completed sub-results are retained in JSON and logs:

- Nine initial host runners passed: ACPI, PCI, routing, DMA, storage/GPT, AHCI,
  NVMe, VirtIO and serial startup.
- IPC host: five test groups passed. Native IPC passed at 64/128/256 MiB.
- IPC lifecycle regression image passed at 64/128/256 MiB.
- ELF/startup host: 44 cases passed; image and VFS paths are exercised by each
  applicable case. Native execution passed at 64/128/256 MiB.
- Graphics host: four test groups passed, plus its USB/console dependencies.
  Graphics guest tests passed at 64/128/256 MiB; the ordinary-image graphics
  fixture refusal test also passed at 128 MiB.
- Phase 8D memory/process regression passed at 64/128/256 MiB, including real
  PMM exhaustion, partial mapping rollback, usercopy boundaries and I/O pinning.
- Scheduler/diagnostic-clock host groups, physical writer refusal, physical
  block mock gates, FAT32, SXFS v3 core/VFS and power-sync mocks passed.
  SXFS includes 42 write/flush cuts, 30 format cuts, full-volume recovery and
  27 VFS cases (including 22 poisoned write/flush cuts).
- USB INTx, MSI and MSI-X tests passed at 128 MiB, as did the both-capability
  one-hub hotplug case.
- Final ordinary ELF and 13-record initramfs inspection passed. The existing
  runner's isolated-fixture/writer symbol check passed. The restored ordinary
  artifacts are inside the source copy; original build artifacts remain intact.

## Exact frame recovery

Each cell records measured initial/final free-frame counts from that workload.
Different images and service sets have different baselines; compare within the
same run, not directly across phases or against historical counts.

| Workload | 64 MiB | 128 MiB | 256 MiB |
|---|---|---|---|
| Native IPC | 14842 / 14842 | 31193 / 31193 | 63895 / 63895 |
| Graphics test image | 14845 / 14845 | 31196 / 31196 | 63898 / 63898 |
| Native ELF | 14916 / 14916 | 31267 / 31267 | 63969 / 63969 |
| Phase 8D memory/process | 14934 / 14934 | 31285 / 31285 | 63987 / 63987 |

Native IPC reports, per profile: 146 creations/terminations/reaps, 84 waits,
four expected contained faults, 15,480 sends, 15,456 receives, six send blocks
and 15,313 receive blocks. Final endpoint/handle/message/waiter/process/open-file
counts are zero, with four expected service-thread slots and zero invariant
failures. The 24-message difference is intentional discard on receiver close.
Endpoint storage remains 74,496 static bytes.

Graphics reports 13 creations/terminations/reaps, 12 waits, one contained fault,
zero process/open-file slots, four service-thread slots and no invariant failures.
The ordinary 128 MiB run recovers 31196/31196 frames. Native ELF reports 466
creations/terminations/reaps, 24 waits, one contained fault, zero process/open-file
slots, three service-thread slots and no invariant failures per profile.

These counts do not cover every kernel allocation category. In particular,
there is no newly unified allocation/DMA/cancellation soak ledger. Exact recovery
is established only for each runner's asserted workload.

## Safety, preservation and limitations

Guest scope is BIOS q35/TCG with one vCPU. IPC/ELF/graphics/lifecycle guests attach
only the private ISO and virtual input devices; storage host fixtures use memory
or regular files. No physical disk was opened, attached, formatted or written.
The existing writer refusal test is allowed only because its unconditional fence
runs before compilation and I/O. The physical block host fixture uses stub
callbacks and counters, not real storage.

Final historical preservation reports **PASS**: 16,079 previous build files
retain their sizes and modification times; 8,883 evidence/log/manifest files
also retain their SHA256 hashes. No changed paths were found. The runner did
not hash every large historical binary; preservation additionally relies on
using a separate copy and never targeting those originals for writes.

`original-source-check.json` compares all 515 initially tracked files against
the external checkpoint. Only the intentional roadmap edit differs; production
sources, existing scripts/tests and historical reports remain unchanged.
Git HEAD remains `1f0a3d7a3665ea95d5feea26c62691d848077bb1`.

The initial failed version-probe attempt remains
under `phase8h-preparation-20261012-173614-650`; its 15,555 pre-existing build
files passed size/mtime checks and 8,573 evidence files passed content hashing.
No baseline tests ran in that failed attempt.

## Evidence index and artifact identity

All paths below are relative to the current run's evidence directory:

- `preparation-summary.json`: commands, exit codes, timings and blocked/pending status.
- `toolchain-sha256.json`, `environment.json`: tools and host/guest configuration.
- `source-sha256.json`: 518 source inputs copied and hash-verified before testing.
- `artifact-sha256.json`: 66 generated ELF/ISO/initramfs/host-DLL hashes.
- `historical-before.json`, `historical-after.json`: preservation checks.
- `original-source-check.json`: initial tracked-file comparison.
- `Phase8G-existing-full.log`: complete inner runner transcript.
- `workspace/build/verification/phase8g-8hbaseline/`: native IPC, lifecycle,
  production artifacts, nested host regressions and inner runner summary.
- `workspace/build/verification/phase8{d,e,f}-8g/`: the three affected phase
  matrices; ordinary graphics has its own `phase8f-8g-ordinary` directory.
- `workspace/build/phase6a-usb-*-8g-{serial,qemu}.log`: USB mode/hotplug evidence.

| Archived artifact under `phase8g-8hbaseline` | SHA256 |
|---|---|
| `production-kernel.elf` | `9B1A731AD000FEFB7AF64B5248D46AB3DDD09C003B60862C32C7D578E30D6B0A` |
| `production.iso` | `1A6419D7E7C4D2669FAD8A5D511304A1E80BDA02AF81960C9EE1F8A36DD75C68` |
| `seyrix.iso` (IPC fixture packaging) | `CF1B407BA7790961992DE620291AD2BA7A18AD0578BB2342F5CA5A422EDADE9F` |
| `ipcserver.elf` | `3BD11339745B3FDFDBC8179C5638E2444DBF8E17AB789A8E3CD0E440A70BF735` |
| `ipcclient.elf` | `87A67AF209C5B634AC3731B63E2FACD49FF2BBBAADD8261102B68D5075E925C9` |

Hashes identify this build; they do not establish reproducible builds across
different paths, timestamps or environments.

The Phase 8G chain does not itself rerun all historical suites, guest filesystem
crash recovery, long-duration endurance, physical boot, UEFI or SMP. The separate
storage selection is recorded below. See
[missing acceptance evidence](phase8h-test-coverage.md). No performance improvement,
full security conclusion or permission to begin Phase 9A is implied.

## Supplemental storage baseline

Command from the original repository root:

```powershell
./tests/Phase8H.ps1 -StorageBaseline
```

Evidence is isolated under
`build/verification/phase8h-preparation-20261012-175541-942/`.
The invocation selects unchanged NVMe/AHCI read tests, SXFS v3 persistence and
commit-interruption tests, and ordinary-image write protection. The earlier
baseline evidence remains unchanged.

The runner exited **0** with `EXISTING_STORAGE_BASELINE_PASS`, all sixteen
outer steps exiting 0, and historical preservation **PASS**. It ran from
17:55:42 to 18:04:43 on 2026-10-12 (Europe/Budapest), about nine minutes including
inventory, builds and preservation. This duration is not a storage benchmark.

| Existing test | Observed result |
|---|---|
| NVMe, 128 MiB, 512-byte sectors | PASS; one namespace, two partitions, MSI-X, read fixture unchanged |
| NVMe, 128 MiB, 4096-byte sectors | PASS; two controllers, three namespaces, six partitions, MSI-X, read fixture unchanged |
| AHCI, 128 MiB, two 512-byte disks | PASS; two namespaces, four partitions, MSI and resource cleanup; snapshot overlays isolate the image |
| SXFS persistence, 256 MiB | PASS; separate writer/reader processes agree on 67,108,864 bytes, 4096 objects, depth 16 and checksum `322739653`; reader leaves the disk hash unchanged |
| SXFS identity/corruption/recovery | PASS for all eleven existing cases: missing, wrong-id, old-id, old-8b-id, wrong-slot, wrong-sector, wrong-capacity, v1, both-corrupt, interrupted-latest and corrupt-latest-metadata |
| SXFS live commit interruption, 256 MiB | PASS for the baseline and stages 1, 2 and 3; each held milestone observed before terminating that disposable QEMU; stages 1/2 recover `old-live`, stage 3 recovers `new-live`; recovery leaves each interrupted disk hash unchanged |
| Ordinary image, 256 MiB | PASS; forbidden filesystem writes leave all disposable/protected virtual image hashes unchanged; ELF, 13-record initramfs and existing fixture/writer symbol checks pass |

All guests use BIOS q35/TCG and one vCPU. The persistence suite has thirteen
guest cases, live cuts use a baseline plus three writer/recovery pairs, and
ordinary protection uses one guest. Together with three storage-read guests,
these are 24 functional guest starts, not a long-duration boot/endurance campaign.
The protected SATA, NVMe, USB and alternate VirtIO devices in these tests are
regular disposable files. No physical device was attached or written.

### Storage resource counters

The three read guests report these raw counters. Free frames are **not equal**
before and after: each difference matches its separately reported retained
architecture-table count. Do not summarize these as unqualified exact PMM
recovery. These existing tests report zero invariant failures.

| Guest | Initial free frames | Final free frames | Retained architecture tables | Active DMA pages before teardown | Final DMA pages |
|---|---:|---:|---:|---:|---:|
| NVMe 512 | 31270 | 31267 | 3 | 38 | 0 |
| NVMe 4096, dual/multiple | 31196 | 31193 | 3 | 76 | 0 |
| AHCI multiple | 31238 | 31236 | 2 | 73 | 0 |

All three end with zero quarantined DMA pages, IRQ handles, processes and file
handles, and two expected service-thread slots. `storage-resource-summary.json`
transcribes the existing serial counters. The SXFS guest suite asserts data,
metadata, image hashes and shutdown behavior; it does not provide the unified
frame/process/allocation teardown ledger required for broader Phase 8H acceptance.

### Supplemental evidence and preservation

Paths below are relative to the supplemental evidence directory:

- `preparation-summary.json`: all commands, arguments, exit codes and elapsed times.
- `source-sha256.json`: 524 source inputs copied and hash-verified.
- `toolchain-sha256.json`: all twelve tool/boot-asset entries match the earlier
  successful baseline's paths, versions and hashes.
- `artifact-sha256.json`: 38 ELF/ISO/initramfs hashes, including archived variants.
- `storage-resource-summary.json`: the raw read-guest counters in decimal.
- `workspace/build/verification/phase7a/` and `phase7c1/`: NVMe/AHCI serial evidence.
- `workspace/build/verification/phase8c/results.json`: thirteen persistence and
  identity/corruption results, image hash, ISO hash and protected-disk hashes.
- `workspace/build/verification/phase8c/live/{baseline,stage1,stage2,stage3}/results.json`:
  held milestones, separate process IDs, recovered contents and image hashes.
- `workspace/build/verification/phase8c/production-protection/results.json`:
  ordinary-image write refusal and unchanged virtual images.
- `workspace/build/verification/phase8h-storage-artifacts/`: archived NVMe,
  AHCI and final ordinary images; SXFS variants are archived by their existing runners.

Historical preservation checked 17,155 prior build files by size/modification
time and 9,339 evidence/log/manifest files by SHA256: **PASS**, no changed paths.
That includes the prior Phase 8H attempts. Large historical binaries retain the
same metadata/isolation limitation stated above. Initial tracked-source checks
continue to show only the intentional roadmap edit, with no production-source
or historical-test changes.

| Selected supplemental artifact | SHA256 |
|---|---|
| NVMe read ISO | `D35D3AFD8F17709877A7A669ECFD15F5C63EFF05AABCC0E7582ECC6E2C5115D3` |
| AHCI read ISO | `A96F4E17CCCB9A5492AEB71BBF9E67545B6F38B3863998C988EAD7994E89F484` |
| SXFS persistence ISO | `47F26CE17FCEE86FF9C4C7C4804EF6EC0B2A21AFC37BAFD752EECE1324F9BD51` |
| SXFS writer/reader disk | `F1BF9E04F6172315B389F511C80654FF044398560794E5F74171D4B91162E178` |
| Final ordinary kernel | `E893E668F8E869EACA76E82DDA6FD21D6E6152B6C0FD8449DC9642CA10E68CE8` |
| Final ordinary ISO | `DA103FBA6FC81559EF0C125969B324E6DD75048BCD26974E8E288F55BADFA020` |

Selected storage baseline PASS does not complete the missing scan, extend
physical/SMP/UEFI acceptance, cover every storage/RAM combination, prove physical
power-loss durability, or establish a performance improvement.
