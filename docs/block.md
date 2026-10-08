# Generic block devices

`block.h` is independent of controller type. The bounded registry has 64 slots,
32-byte names and monotonically increasing nonzero kernel IDs. Registration
rejects duplicate names, invalid geometry, capacity multiplication overflow and
exhaustion. Every device records logical block size/count, byte capacity,
read/write/flush capabilities, callback and private context. Registry mutations
belong to the control thread with interrupts disabled. Device pointers must not
outlive unregister; IDs are the lookup identity and are never reused.
Retain a borrowed pointer with interrupts disabled before allowing preemption,
keep that reference across reads/yields, and release it with interrupts disabled.
Mounts and the shared storage readtest follow this lifetime contract. USB removal
keeps a retained tree offline until its references are released.

`block_read` takes an LBA, a nonzero block count, a kernel buffer and its exact
length. It rejects overflow, a mismatch and any range beyond the device. It
returns one explicit result, never a silently shortened transfer. Device
callbacks may sleep; no user pointers or IRQ callers are accepted by NVMe or AHCI.
Writes and flush use explicitly published callbacks. Unsupported capabilities
fail without driver submission. Write success means accepted data; only a real
supported flush supplies the device durability guarantee. Submitted write/flush
failures may return `BLOCK_WRITE_UNKNOWN`; callers must never replay them
automatically. Retained offline devices return `BLOCK_OFFLINE`. FAT32 remains
read-only. See [Phase 7D](phase7d-writable-block-report.md) for backend semantics
and the isolated disposable/physical test policies.

Partition devices share their parent's geometry, carry a first LBA and translate
through the parent's validated read/write API. Flush reaches the parent cache.
Both child and parent range checks apply.
A parent cannot unregister while registered children exist. Child publication is
rolled back on failure. VFS mounts retain block devices until unmount. There is
no block cache or asynchronous block API.

Native contract tests: `tests/StorageHost.ps1`. Guest partition boundary and
read-stress tests: `tests/StorageQemu.ps1` with a Phase7A test image.
AHCI uses the same geometry, capabilities, validation and partition path;
`tests/AhciStorageQemu.ps1` verifies it with a Phase7C1 test image.
