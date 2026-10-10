# Phase 7E physical reboot synchronization investigation

## Observed failure

On the reported UEFI machine, ACPI reset and S5 validate, but `reboot` returns before any ACPI operation:

```text
Power: synchronizing writable storage
Power operation refused: writable storage synchronization failed.
```

No destructive physical test was run during this investigation.

## Complete path

The Ring 3 shell maps `reboot` to `power(1)`. Syscall 16 dispatches to `power_request(false, false)`. The coordinator admits only one request, then calls the storage synchronization boundary while interrupts remain enabled. It enumerates the block registry, ignores partitions, ignores read-only roots, and invokes `block_flush` on each writable root. `block_flush` validates registry/offline state and returns `BLOCK_UNSUPPORTED` when either `flushable` is false or the callback is absent. Any non-`BLOCK_OK` result refuses the power operation. Only after all synchronization succeeds does the coordinator quiesce AHCI, NVMe, and VirtIO, disable interrupts, and attempt ACPI reset and bounded fallbacks.

Therefore the observed physical failure is before ACPI and is caused by at least one registered root device which is marked writable and whose flush returned a non-success status.

## Established defect and unresolved physical identity

The original loop flushed every writable root solely because it was write-capable. It did not identify the device and did not distinguish unsupported, offline, timeout, I/O error, or ambiguous completion. This can unnecessarily submit flushes to devices Seyrix has never written. It does **not** incorrectly turn `BLOCK_UNSUPPORTED` into success; unsupported flush correctly fails closed.

The driver registrations show several legitimate write-capable/no-flush combinations:

- AHCI: writable for accepted ATA devices; flush callback only when IDENTIFY advertises FLUSH CACHE EXT.
- NVMe: writable namespaces; callback currently installed only when the controller reports a volatile write cache.
- VirtIO Block: writable unless device read-only; callback only with the flush feature.
- USB BOT: writable according to MODE SENSE; callback only when SYNCHRONIZE CACHE support is detected/probed.

Read-only devices are not flushed by the coordinator. The prior code silently skipped offline roots; diagnostics now classify an offline writable root as a synchronization failure instead of implying success.

The existing evidence contains no physical `storage` inventory or per-device flush result. Consequently it cannot establish whether the failing device is the Patriot SATA SSD, the boot USB device, an NVMe namespace, or another controller. Naming one would be guessing.

## Focused change

The synchronization boundary now prints, for every root device:

- block name and stable registry ID;
- inferred native driver (`AHCI`, `NVMe`, `USB BOT`, `VirtIO Block`, or `unknown`);
- writable and flush-capable state;
- online/offline state;
- action, exact `BLOCK_*` result, and human-readable reason.

`power status` prints the same candidate inventory without performing I/O, using dispositions `skip-read-only`, `flush-required`, `refuse-no-flush`, or `refuse-offline`. A failed reboot still refuses safely. No flush result is suppressed, converted to success, or bypassed. No write authorization or device durability rule changed.

On the next physical boot, run only:

```text
power status
```

Capture the `Power synchronization candidates` lines. This is read-only and is sufficient to identify the device/controller before another reboot attempt. If a reboot is then attempted, capture every `Power sync:` line and the final result. Do not run any Phase 7D or scratch-write command.

## Regression evidence

`tests/PowerSyncHost.ps1` covers:

- read-only root skipped without invoking flush;
- writable/flush-capable root returning `BLOCK_OK`;
- writable/no-flush root returning `BLOCK_UNSUPPORTED` and refusing power;
- offline writable root refusing power;
- `BLOCK_IO` and `BLOCK_TIMEOUT` failures refusing power;
- identity, driver, state, exact result, and reason output;
- read-only `power status` inventory causing zero flush calls.

`tests/Phase7E.ps1` includes this focused host gate. BIOS and UEFI QEMU runs still require QMP `RESET` and `SHUTDOWN` events, not console disappearance.

## Conclusion

The coordinator failure mechanism is established: a writable root produced a non-successful flush, and the old diagnostics discarded its identity and result. The exact physical root cause remains pending the new read-only inventory from the affected machine. This patch intentionally stops at observability and fail-closed classification rather than guessing or weakening synchronization.
