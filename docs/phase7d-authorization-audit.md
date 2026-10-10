# Physical Phase 7D refusal audit

Historical report: the former serial pin below is superseded by the verified raw
ATA capture and correction in [phase7d-corrected-patriot-identity.md](phase7d-corrected-patriot-identity.md).

No physical write or flush was authorized. The reported refusal occurs before
block retention, interactive confirmation, fresh IDENTIFY, block authorization,
snapshot, write, or flush. It is emitted when the number of complete identity
matches is not exactly one, or no such device passes topology and state checks.

| Predicate | Expected | Observed from hardware report | Result |
|---|---|---|---|
| Backend | AHCI/SATA | AHCI/SATA, identified AHCI port | PASS |
| Model, exact including terminator | Patriot Burst | Patriot Burst | Reported match |
| Serial, exact including terminator | 7FEE070A0C0800285881 | 7FEE070A0C0800285881 | Reported match |
| Sector count | 468862128 | 468862128 | PASS |
| Logical sector bytes | 512 | 512 | PASS |
| WWN advertisement | absent | NOT ADVERTISED | PASS |
| FLUSH CACHE EXT | yes | supported | PASS |
| PCI segment/bus/device/function | 0000:02:00.1 | Not included in report | UNKNOWN |
| AHCI port | 4 | 4 | PASS |
| Policy pinned | yes | Image built with serial, absent-WWN policy, controller | PASS in build policy |
| Stable topology policy | yes | Image built with exact controller and port | PASS in build policy |
| Registered block | present | sata1 printed by block inventory | PASS |
| Port failed | no | Not included in report | UNKNOWN |
| Controller failed | no | Not included in report | UNKNOWN |
| Block offline | no | Not included in report | UNKNOWN |
| Block writable | yes | Not included in report | UNKNOWN |
| Block flushable | yes | Not included in report | UNKNOWN |
| Complete identity/capability match count | exactly 1 | Not printed by old image | UNKNOWN |

The enumeration name is only a display label. Toshiba cannot satisfy the exact
model predicate. NVMe is not represented by a SATA port and cannot become the
physical target. Absent WWN is checked as absent; no replacement identifier is
used. The serial storage has 21 bytes, including termination, and accommodates
the authorized serial. The build splits PCI 0000:02:00.1 into segment 0, bus 2,
device 0, function 1, with port 4. No discrepancy is demonstrated by the supplied
values; changing the topology policy without its observed value is unjustified.

Later authorization predicates, not reached by this refusal:

- block_retain: registered/live device, no reference-count overflow.
- exact runtime confirmation phrase; preexisting keyboard input discarded.
- physical_matches again after input; SATA link/signature still present.
- target not busy and no outstanding command.
- fresh IDENTIFY succeeds and parses; exact model, serial, geometry, flush and
  absent-WWN policy revalidated; cached state/topology revalidated.
- block_physical_authorize: no existing armed target; live root block; online;
  retained; writable and flushable; exact 468862128 sectors and 512-byte sectors.
- scratch routine: root device, exactly LBA 468861000 and count 32, 512 bytes,
  writable, flushable, bounded buffers; original snapshot must succeed.
- each block_write: armed target pointer only; all sectors within
  468861000..468861031; ordinary block bounds, online state and callbacks valid.
- each block_flush: armed target pointer only; live, online, flushable callback.
- PASS: both pattern readbacks and original restoration compare exactly.

Diagnostics change: before refusal or confirmation, every registered SATA device
gets expected/observed PASS/FAIL rows for all preflight predicates. Uniqueness
uses the existing complete identity/capability count; diagnostics do not change
authorization. Compilation passed with the exact real hardware macros and
strict warnings. No fresh physical image was produced because the failed field
has not yet been identified and corrected.
