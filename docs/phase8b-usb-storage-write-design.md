# Phase 8B — controlled USB storage writes design

Status: design only. USB WRITE and cache synchronization commands remain
unimplemented and disabled. Ordinary USB storage continues to register as
read-only. This design keeps the Phase 7D physical authorization mechanisms
separate and disarmed.

## Goals and constraints

Phase 8B may add one explicitly authorized scratch transaction to a USB mass
storage device. It must not enable general USB disk writes, filesystem writes,
partition editing, formatting, or automatic repair. Whole-device ownership
never grants whole-device I/O. Every accepted operation is bound to one exact
USB device, LUN, interval, run identifier and one-time authorization.

Production images keep the current SCSI allowlist. The write path belongs only
in an isolated experimental build with an explicit compile-time test mode and
runtime authorization. The verifier image is read-only. No physical writes are
part of Phase 8A.1.

## Target identity and authorization

Do not identify a target by `usbN`, capacity, vendor/product text, or USB port
alone. Names are assigned by discovery order, capacities can collide, bridge
strings can identify an adapter instead of the disk, and topology may change.
An authorization record must bind at least:

- USB VID/PID/revision and the complete controller/root-port/hub-port path;
- the device's USB serial and SCSI VPD page 0x80/0x83 logical-unit identity
  when those identifiers are present and internally consistent;
- LUN 0, SCSI inquiry strings, logical block size and total block count;
- exact backend/controller identity, one scratch start/count/last LBA, and
  the original-range snapshot digest;
- a schema/build version, unique run ID, expiry where a trusted clock exists,
  operation stages, ownership declaration and authorization digest/signature.

Bridge-reported values must be labeled as bridge-reported. If no stable unit
identity is available, identities conflict, multiple devices match, geometry
changes, or the approved topology changes, fail closed. Do not silently fall
back to a name, capacity match, different port, or a different disk.

Authorization is explicit enrollment by the storage owner, never inferred from
an empty sector scan. Before the first command, show the full identity, range,
operation order, saved original-data location/digest, failure implications
and authorization digest. Require one fresh, deliberate, run-bound physical
confirmation after device rediscovery. Re-check identity, uniqueness, geometry,
range and ownership immediately after confirmation. Stale, malformed,
duplicated, unknown-field or replayed authorization data is rejected.

## Protected media and scratch ownership

All devices except the one exact authorized USB LUN remain protected. Reject
the boot device, system/root media, any mounted or open device, any root with
unrelated users, every non-target controller/device, and ambiguous or changed
topology. The experimental build should avoid initializing other block
controllers where possible, but that does not by itself prove USB ownership.

The scratch interval is explicit and bounded with checked subtraction-based
arithmetic. It must be outside the MBR, both GPT copies/arrays, every partition,
and recognized filesystem, RAID, LVM, vendor or other metadata. Unknown or
unvalidated metadata is a rejection. The range must be backed by an independent
owner reservation or explicit disposable-device ownership. Negative scans do
not create ownership evidence.

Acquire one exclusive lease over the retained root and exact interval before
I/O. The lease binds the live registry identity, full target identity, run ID,
and range. It prevents other block I/O, mounts, topology replacement, removal
or another transaction from using the device until the transaction completes
or fails closed. Require no mounted descendants, open handles or other retained
owners before acquisition. No alternate-device fallback is permitted.

Before writing, capture the entire original range to a separately controlled
snapshot artifact. Verify its length and digest, and bind that digest and exact
identity/range into the authorization. Do not rely on RAM as the only copy if a
reboot check is part of the transaction. If the snapshot is unavailable or
cannot be authenticated, refuse the write. A snapshot is not proof that an
otherwise unowned range is safe to overwrite.

## Transaction and reboot verification

Each operation is a finite state machine. It never chooses a new range or
extends the approved range. Data patterns and expected hashes are generated
before submission and recorded with the run ID.

1. **Preflight:** read and revalidate target identity, geometry, range,
   exclusive lease, metadata exclusions and authorization. Read the complete
   original range twice and require byte equality with the external snapshot.
2. **Write:** submit one bounded scratch pattern using exact LBAs/count. Split
   only at approved boundaries. A submitted write is never automatically
   retried.
3. **Flush:** after successful write completion, issue the approved cache
   synchronization command with IMMED clear. Flush success is not a substitute
   for readback and cannot reverse a write.
4. **Readback:** read the full range and compare every byte to the expected
   pattern. Record exact result and digest.
5. **Reboot verification:** reboot into a separate read-only verifier. It
   rediscovers the device and revalidates identity, geometry, range and run
   record, then reads and compares the expected pattern. The verifier has no
   write or flush CDB path.
6. **Restoration:** only after verified identity and explicit restoration
   authorization, a separate test build restores the captured original bytes,
   flushes, reads back and compares. Then reboot to the read-only verifier a
   final time and prove the original digest persists. Do not claim restoration
   until this last check passes.

The external run record distinguishes pattern verification from restoration
verification. A successful in-session readback alone is not reboot evidence.
Failure or loss of the run record never authorizes a guessed restoration write.

## BOT/SCSI command boundary

The normal build retains the existing strict read-only command whitelist. The
experimental build may add only SCSI WRITE(10) `0x2a`, WRITE(16) `0x8a`, and
SYNCHRONIZE CACHE(10) `0x35`, behind a compile-time boundary and the exact
authorization state machine. No MODE SELECT, FORMAT UNIT, UNMAP, ATA pass-
through, WRITE SAME, WRITE AND VERIFY, or general filesystem command is added.

Each CDB builder validates opcode, flags/reserved fields, LBA/count encoding,
block-size multiplication, exact byte length, transfer direction and approved
range before constructing a CBW. Use bounded command chunks and the existing
owned DMA pages; do not DMA from caller buffers. For every CBW/CSW, retain
strict signature, exact wrapper length, nonzero matching tag, LUN, command
length, residue and status checks. A successful WRITE requires complete OUT
data and a valid passed CSW with zero unexpected residue. Malformed, short,
phase-error or contradictory responses cannot be reported as success.

The normal production path must reject these opcodes before any CBW is
submitted. Diagnostic read-only mode must also reject them. Build-time symbols,
link maps and an opcode-submission test must prove write code is absent from
ordinary and verifier images.

## Failure and DMA safety

Before submission, validation/busy/authorization errors leave media untouched.
After a WRITE CBW may have reached the device, timeout, disconnect, cancellation,
short data, stall, malformed CSW, phase error or controller fault means
`WRITE OUTCOME UNKNOWN`. A later CSW or reset cannot prove that no blocks
changed. Do not issue another write, automatic retry, or speculative restore.
Freeze the target and record the exact stage, tag, CDB, range and DMA ownership.

After timeout or disconnect, quarantine the controller, endpoint rings, CBW,
data buffers and device context until hardware quiescence is proven. Never free,
reuse or remap DMA memory while xHCI may still own it. BOT reset/clear-halt may
restore command transport only after the existing xHCI endpoint stop/reset and
dequeue rules prove DMA safe; it must not replay the failed WRITE. If quiescence
cannot be proved, keep the resources quarantined until reboot. Verification or
restoration requires a fresh boot and fresh identity/authorization checks.

A flush timeout/error is also uncertain durability, even if the write CSW
passed. Keep the run pending/unknown; never infer persistence from a later
transport success. A reboot verifier may report observed bytes, but must not
resolve unknown authorization or automatically write a repair.

## Build separation and acceptance gates

1. **Phase 8B.1:** host-only BOT/SCSI command builders and state-machine tests.
   Fault-inject malformed CBW/CSW, short OUT/IN stages, residue, timeout,
   disconnect, stall, reset failure and DMA-not-quiesced states. Assert normal
   read-only builds submit no write/flush CDB.
2. **Phase 8B.2:** isolated experimental build, disposable regular-file-backed
   USB QEMU fixtures only. Verify command ordering, bounds, write/flush/readback,
   failure outcome and host-side image hashes. No physical device access.
3. **Phase 8B.3:** read-only reboot verifier and restore state machine over
   disposable QEMU media. Exercise interruption at every boundary.
4. **Later hardware proposal:** separate review of target identity, ownership,
   snapshot/restore logistics, build digest, run record, confirmation and
   recovery. This design alone does not authorize physical writes.

Keep the regular product image read-only throughout. Produce a distinct
experimental test image and a separate read-only verifier image, each with
visible build identity, reproducible flags, opcode/link-map audit and artifact
digest. Do not expose the experimental CDB builder in production shell,
userspace syscalls or mount/filesystem code. The verifier must not link any USB
write/flush submission path.
