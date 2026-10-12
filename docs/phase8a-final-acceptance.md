# Phase 8A final acceptance

Date: 2026-10-11. **Overall status: COMPLETE for the bounded, isolated QEMU
writable-filesystem subset.** This is not a production filesystem or a physical
power-loss safety claim. No physical storage write was performed.

## Seven acceptance criteria

| Criterion | Result | Executed evidence |
| --- | --- | --- |
| 1. Disposable QEMU format/mount | PASS | Exact GET_ID/topology/38x512 grant; explicit format and mount in writer guest |
| 2. File create/write/read/remount through kernel interfaces | PASS | Native syscall/VFS path, 21-byte verification, repeated remount, distinct reader QEMU without format |
| 3. Directories | PASS | mkdir/lookup/ls in both guests; native readdir and nonempty-directory rejection |
| 4. Invalid metadata rejection | PASS | Separate QEMU header/payload/interrupted-state rejection without writes; host checksummed structure/cycle/generation cases |
| 5. Write/flush errors without unsafe retries | PASS | 18 core and 12 adapter/VFS failure cuts; callback counts, poisoned operations and retained claims |
| 6. Regressions and separate-QEMU persistence | PASS | Host storage/FAT32/power/physical guards; VFS/scheduler/process at 64/128/256 MiB; shell; FAT32 guest; BIOS/UEFI power; distinct writer/reader shutdown |
| 7. Physical authorization remains protected | PASS | Unchanged physical scratch predicates; host guard regression; isolated generic writes disabled; ordinary SXFS symbols absent and requests denied; protected virtual hashes unchanged |

## Architecture and code changes

SXFS version 1 retains its fixed two-bank format. `sxfs_kernel.c` supplies the
existing-block adapter and optional VFS callbacks. The grant requires the actual
modern VirtIO instance, PCI `0000:00:06.0`, zero-padded GET_ID `SEYRIX-SXFS-8A`,
512-byte sectors and exactly 38 sectors. Registry ID is rechecked after identity
I/O, before acquiring the claim. The GET_ID command shares the driver's existing
queue, bounce buffer, IRQ completion and bounded timeout.

The exclusive whole-root claim rejects parents, descendant aliases, existing
references, duplicate owners, outstanding writes, uncertain completion and power
freezes. It retains the root until clean unmount. New partitions cannot alias a
claimed root. The Phase8A build disables ordinary block writes for all devices;
filesystem writes require the matching owner. Physical-driver roots cannot be
claimed. No physical scratch grant becomes a filesystem grant.

VFS adds optional write/change/refresh/sync/release callbacks. Read-only drivers
leave them null. Brief IRQ guards serialize mutations and lifecycle operations
against active readers; actual I/O runs through the interrupt-enabled VFS worker.
Open objects cannot be removed, and active descriptors prevent unmount. Vnode
lifetime tokens reject deleted/reused/remounted objects. Writes/truncates refresh
all open sizes. Read-only opens cannot write.

The additive native ABI exposes explicit format/mount/sync, create, mkdir, remove
and truncate. OPEN flag 1 opens an existing writable file; flag 0 is unchanged.
Paths use bounded checked usercopy. Writes copy at most 512 bytes into a kernel
buffer before one transaction. Offsets advance only on success. Shell commands
reach these interfaces through VFS, and `/initramfs` remains immutable.

Isolated power requests run in an I/O worker, acquire the VFS control barrier,
and refuse mounted or poisoned SXFS. Clean unmount must succeed first. Existing
block-generation synchronization and controller quiescence then run. There is
no generic dirty-page writeback service. Ordinary builds exclude the SXFS core,
adapter, owner APIs and native acceptance program.

See [the design](phase8a-filesystem-design.md) for on-disk structures, ordering,
errors, authorization and lifetime details. [The report](phase8a-report.md)
retains the initial host-only milestone as historical evidence.

## Exact executed commands and builds

These commands executed successfully from
`C:\Users\quake\Desktop\Coding\Seyrix`; each returned exit code 0:

```powershell
./tests/SnapshotFsHost.ps1
./tests/SxfsVfsHost.ps1
./tests/Fat32Host.ps1
./tests/StorageHost.ps1
./tests/PhysicalBlockHost.ps1
./tests/PowerSyncHost.ps1
./scripts/Build.ps1 -Phase8A -BootCheckpoint 0
./scripts/New-Image.ps1 -Phase8A
./tests/Phase8AQemu.ps1
./tests/Phase8A.ps1
./tests/Phase8AQemu.ps1 -Production
./tests/Phase8A.ps1 -SkipRegression
git diff --check
```

The full suite executes `VfsRegression.ps1`, `Interactive.ps1 -MemoryMiB 128`,
`Fat32Qemu.ps1`, and `Phase7E.ps1 -SkipBuild`. VFS regression builds an actual
regression kernel, inspects ELF/initramfs, and executes
`Smoke.ps1 -MemoryMiB 64/128/256 -TimeoutSeconds 120`. Its finalizer restores the
ordinary build. The acceptance-only rerun verifies the final isolated sources
and also restores the ordinary kernel/image. Both isolated and ordinary C17
kernel/userspace builds pass with warnings treated as errors.

The fixture suite verifies freestanding ELF compatibility and expected compile
rejection without either build gate. The final ordinary link map was checked
for absence of `sxfs_prepare`, `sx_exec` and `block_write_owned`.

Initial failed development attempts were not counted as PASS: the shell lacked
`stdbool.h`, the host test used an unavailable `strcmp` declaration, and a second
GET_ID encountered old bounce-buffer padding. These were corrected before the
successful acceptance runs. GET_ID now clears its buffer before identification.

## Host, fault-injection and regression results

- Core operations pass: create/read/write, sparse zeroing, truncate, directories,
  reclamation, full volume, full 512-byte binary data, huge offsets, maximum tree
  depth, remount and BUSY guard rejection.
- Core failures pass: four mount-read locations; sync/unmount flush failures;
  18 before/after/torn commit cuts; ten corruption locations; twelve checksummed
  malformed structures; six generation/order violations; generation exhaustion;
  two directory cycles; twelve interrupted-format cuts; seven cache-discard
  crash cuts; separate host-process file persistence.
- Adapter/VFS tests pass: claims and aliases, physical rejection, registry
  retention, stale vnodes/closed descriptors, rights, live sizes, open-reference
  removal/unmount rejection, reentrant read/mutation/power exclusion, full volume,
  remount and 12 poisoned write/flush cuts. A mount-read error retains its poisoned
  claim; corrupt metadata releases its clean claim. Power readiness/barriers pass.
- FAT32 host passes all 42 geometry/corruption fixtures with zero escaped reads,
  including content, offsets, EOF, fragmented chains and handle recovery.
- Storage host passes block/GPT/namespace/PRP/partition bounds, ownership
  signatures and reads, protected writes and flush propagation.
- Physical guard host passes disarmed/protected-device/scratch-range/partition/
  disarm contracts. No physical driver command is submitted by this fixture.
- Power host passes clean/read-only handling and refusal for unsupported/offline/
  I/O/timeout results. Existing ACPI host validation passes.
- VFS/process/scheduler guests pass at 64/128/256 MiB. Each executes 20 native
  filetest cycles with exact PMM/handle recovery. Scheduler register/preemption,
  blocked/wake/stale-ID and process-isolation assertions also pass.
- The 128 MiB keyboard-driven Ring3 shell session passes with exact PMM recovery.
  Existing NVMe/GPT/FAT32/VFS shell ls/cat/stat/checksum, failed mount recovery
  and remount pass at 512-byte sectors with MSI-X/BIOS.
- BIOS/UEFI power status, actual reset/shutdown QMP events, firmware-setup refusal
  and UEFI multi-backend clean-storage inventory pass.

## Separate-QEMU persistence evidence

The final run starts writer QEMU PID **2308**, waits for ACPI shutdown and exit
code 0, then starts reader QEMU PID **26244**. Both use the same raw disk, Q35/TCG,
one vCPU, 256 MiB RAM and VirtIO writeback caching. No guest memory/snapshot is
reused. Exact commands, serial output and stderr are preserved per process.

The writer explicitly formats/mounts, creates `/acceptance/file`, writes
`sxfs-persist-20261011` (21 bytes), and verifies content, directory and size.
`/initramfs/bin/sxfstest` executes native pointer/rights/descriptor/live-size/
directory/full-volume/reuse/remount assertions while preserving this file.
Mounted-volume shutdown is refused. Sync/unmount succeed; later shutdown exits.

The reader mounts without formatting and verifies the original directory, bytes
and size. It repeats unmount/mount three times, then exercises temporary-file
truncate/remove before clean shutdown. Its later explicit mutations explain why
the final image hash differs from the writer's hash:

```text
Writer SHA256: e98f6a91018b2afb2ce875ec8ff933693355eb522626ab5a51371919ceb30f05
Final SHA256:  8080ca085b1fa758976b8ec30e9aa14af1de4e9368a5b3ca381b6c2a6e6e94b6
Isolated ISO: c25ff59d1992e96390cb783b686e3c7f8e7977b85bca01fe6872d27fc11ca6a5
```

Preserved under `build/verification/phase8a/`:

- `results.json`, `sxfs-disposable.img`, writer/reader serial and stderr logs,
  and command JSON. The JSON records process IDs and all image hashes.
- Six separate negative guest cases and their images/logs: missing disk, wrong
  GET_ID, wrong capacity, corrupt header, corrupt payload and interrupted-commit
  state. Existing negative images remain byte-identical after rejected mounts.
- `artifacts/`: tested isolated ISO, kernel ELF/link map, initramfs and acceptance ELF.
- `suite.log`: full acceptance/regression transcript. `suite-acceptance.log`:
  final isolated-source verification rerun.
- `production-protection/`: ordinary guest images/logs/commands and PASS JSON.
  Format/mount/create/write return ROFS; initramfs content remains correct;
  all five image hashes are unchanged.

Existing VFS/FAT32 regression evidence remains under
`build/verification/phase7b/`, and shell evidence in the standard shell output
paths. The existing Phase7E runner removes its temporary guest files; individual
power logs are not claimed as preserved Phase8A artifacts.

## Safety and limitations

All four protected virtual SATA/NVMe/USB/alternate-VirtIO image hashes are
unchanged after isolated acceptance. No raw Windows disk, USB flash, physical
format or partition tool was used. Pre-existing physical-acceptance workspace
edits were preserved. Existing physical authorization predicates are unchanged.

Limits remain 15 non-root objects, 512 bytes per file and exactly 38x512 bytes.
There is no variable extent allocation, rename, permissions, repair, general
production writable mount, SMP guarantee or full POSIX layer.

Fault tests establish the documented fail-closed model under deterministic host
faults. The QEMU interrupted-state image is crafted, not a claim of killing a
guest at an exact DMA completion. Live QEMU driver write/flush faults and physical
power loss were not tested. Flush guarantees depend on the backend. Interrupted
commits can make the whole volume unmountable; uncertainty retains a poisoned
claim until external restart. Checksums are noncryptographic. The test identifier
does not authenticate a malicious hypervisor.

Phase 8B, GUI, networking and package management were not started. Work stops
at this verified Phase 8A subset.
