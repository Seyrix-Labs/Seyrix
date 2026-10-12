# Phase 8A engineering report

Date: 2026-10-11.

## Completion update

**Overall Phase 8A status: COMPLETE for the bounded, isolated QEMU subset.**
All seven final criteria pass with executed host/kernel/guest evidence. Larger
files, recovery repair, generic production writable mounts and SMP remain outside
this accepted subset.

The host-only milestone below is historical. Kernel/VFS integration and
separate-QEMU persistence have now executed successfully. The completion change
adds an isolated virtual-volume grant, existing-block adapter, optional VFS
mutation/lifecycle callbacks, stable vnode tokens, bounded native syscalls, shell
commands and power exclusion. The ordinary kernel still excludes SXFS, and no
physical writes were performed.

The authoritative final criterion-by-criterion status, commands, regression
results, image hashes and evidence paths are in
[phase8a-final-acceptance.md](phase8a-final-acceptance.md). The updated
[design](phase8a-filesystem-design.md) describes the actual grant and lifecycle.

## Historical host-only milestone

### Delivered outcome

A bounded, persistent writable filesystem foundation is implemented and verified
against disposable host fixtures. **Phase 8A is not complete:** kernel writable
mounts and separate-QEMU reboot persistence are PENDING. This report records the
smaller verified foundation permitted by the request, without counting host
results as kernel or QEMU acceptance.

The new files are `kernel/include/seyrix/snapshotfs.h`,
`kernel/fs/snapshotfs.c`, `tests/snapshotfs_host.c`,
`tests/snapshotfs_host.py`, and `tests/SnapshotFsHost.ps1`. The companion
[design document](phase8a-filesystem-design.md) records architecture review,
format/versioning, operation limits, error semantics, ordering and integration
requirements. No existing kernel source or build configuration was changed by
this work. The normal build does not include the new filesystem.

SXFS supplies explicit fixture authorization, format/mount, regular file creation,
offset reads/writes, truncate, directory creation/lookup, remove/reclaim, metadata
validation, synchronization and clean unmount/remount. Two complete snapshots
and ordered invalidation/payload/header flushes provide a simple fail-closed
commit boundary. The existing read-only FAT32 implementation is preserved.

The scope stops at the host fixture boundary because the current VFS lacks
mutation/lifecycle callbacks and stable writable metadata, while current physical
scratch authorization cannot authorize a filesystem. Calling block writes based
only on device capabilities would bypass ownership. The implementation does not
take that shortcut. A proper QEMU-only owner/grant and VFS lifetime design require
additional work before a kernel mount is safe.

### Executed verification

All commands below executed successfully in this workspace on 2026-10-11.
Each returned exit code 0. Compilation uses C17, `-Wall -Wextra -Werror`; the new
fixture additionally uses `-Wpedantic`. No QEMU command or physical write was run
for this phase.

`./tests/SnapshotFsHost.ps1`:

- PASS: freestanding x86-64 ELF compilation of the fixture core.
- PASS: compiling without the fixture opt-in is rejected by the explicit source
  fence. This expected compiler failure is checked, not reported as a successful
  production compile.
- PASS: denied format/mount perform zero read/write/flush callbacks.
- PASS: create/read/write, zero-filled sparse gaps, shrink/extend truncate,
  duplicate/invalid/overlong names, remount contents, directory lookup,
  nonempty-directory removal rejection, all 15 slots full, removal and reuse,
  and atomic guard BUSY rejection.
- PASS: maximum object-bound directory depth, complete 512-byte binary data,
  remount equality, and huge read/write offset bounds.
- PASS: four mount-read failure locations; no further I/O from the poisoned
  session. Separate sync and unmount flush failures likewise poison the session.
- PASS: 18 mutation failure scenarios: six write/flush events, each failed before
  completion, after full completion, and after partial completion. Partial failed
  writes may reach durable media without a successful flush. Failed flushes can
  copy some or all cached bytes. Callback counts prove no later automatic retry.
  A fresh mount either rejects metadata or exposes exactly old/new file contents.
- PASS: ten damaged header/payload locations across both banks are rejected.
- PASS: twelve independently rechecksummed malformed entry/data structures,
  covering parent/type/size/free-slot/name/reserved invariants, are rejected.
- PASS: six independently rechecksummed generation/order violations are rejected.
- PASS: generation exhaustion returns FULL before any write/flush callback.
- PASS: two independently rechecksummed directory cycles, one in each bank,
  are rejected by bounded ancestry validation.
- PASS: twelve interrupted-format event cuts reject mounting the incomplete image.
- PASS: seven commit crash cuts discard volatile cache and permit only exact
  old/new content or mount rejection.
- PASS: separate host writer and reader processes create a directory/file,
  persist bytes to `build/snapshotfs-disposable.img`, and verify lookup/content
  from a new process. This is host process persistence, not QEMU persistence.

`./tests/Fat32Host.ps1`: PASS, all 42 geometry/corruption fixtures. The production
VFS/FAT32 harness verified independent SHA256 content, offsets, EOF, fragmented
chains, directory boundaries, handle exhaustion and recovery, with zero escaped
reads. These tests executed against the existing implementation.

`./tests/StorageHost.ps1`: PASS, production block registry/geometry/bounds,
namespace/PRP/GPT/partition validation, bounded filesystem/RAID/LVM ownership
inspection, real scratch fixture reads, generic write bounds/protection/retention,
and flush propagation.

`./tests/PhysicalBlockHost.ps1`: PASS, existing physical gate disarmed state,
protected-device rejection, scratch bounds, partition rejection and disarm
contracts. This is a host guard test; it does not write physical media.

`./tests/PowerSyncHost.ps1`: PASS, read-only skip, writable flush and refusal of
unsafe power actions on unsupported/offline/I/O/timeout outcomes.

`git diff --check`: PASS, no whitespace errors in tracked changes. New files were
also compiled or reviewed directly. A full kernel/image build was not run; the
kernel build source list and runtime sources were not changed by this phase.

### Acceptance status at the host-only milestone

1. Disposable volume format and mount: **PASS in host fixtures; PENDING in QEMU**.
2. Create/write/read verified after remount: **PASS in host fixtures**.
3. Basic directory creation/lookup: **PASS in host fixtures**.
4. Invalid metadata rejection: **PASS under the documented host fault model**.
5. Write/flush failures without unsafe retries: **PASS in host fixtures**.
6. Relevant executed read-only/block/physical-guard/power regressions: **PASS**.
   Kernel end-to-end filesystem and separate-QEMU persistence: **PENDING**.
7. No broadened physical permissions: **PASS by unchanged transport/gate/build
   code and executed physical guard regression**.

Overall Phase 8A status: **PARTIAL / PENDING**, with a verified fixture foundation.

### Safety and limitations at the host-only milestone

The test backend is a byte array with volatile cache and durable image. It has
no raw disk or physical device handle. Its optional file output is the fixed
disposable image under `build`. The fixture opt-in cannot be interpreted as a
production disk grant. The source fence is a build restriction, not security
against a developer intentionally changing code or supplying dishonest callbacks.

This format is experimental and incompatible with FAT32. Files are limited to
512 bytes, objects to 15 non-root entries, and volume geometry to 38 sectors.
There is no readdir, path parser, rename, permissions, hard links, variable extent
allocation, VFS adapter, writable syscall, shell command or boot automount.
Indices can be reused; persistent handles are not implemented. No real concurrent
client stress, QEMU reboot, hypervisor persistence, host power-loss or physical
power-loss claim is made. Interrupted commits may permanently reject mounting;
there is intentionally no repair tool. Checksums are noncryptographic.

Future Phase 8A work must establish virtual-only ownership/authorization,
transport and power synchronization, VFS lifetime/handle semantics, native ABI
integration and deterministic QEMU fault/reboot tests. GUI, networking, package
management and Phase 8B were not started.

The workspace already contained changes in `docs/roadmap.md`,
`docs/phase7d-final-physical-acceptance.md`, `kernel/firmware/power.c`,
`tests/physical_block_host.c` and an untracked Phase 7D readiness report. Those
changes were preserved. Only a new Phase 8A section was appended to the roadmap;
prior Phase 7D statements were not rewritten or treated as new test evidence.
