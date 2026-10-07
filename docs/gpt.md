# Read-only GPT discovery

The parser reads through generic block devices and supports 512/4096-byte logical
blocks. It requires a protective MBR with one type-EE entry covering the disk;
hybrid MBRs are rejected. Media without a protective MBR is left as a raw device.
A protective MBR followed by invalid GPT metadata is reported as rejected.

Both primary and backup headers must have the signature, revision, bounded header
size, zero reserved field, matching usable range and disk GUID, reciprocal current
and alternate LBAs and valid CRC32. The backup header must be at the last LBA.
Entry locations must stay outside the usable range and within disk bounds.
Arrays are read one logical block at a time to support constrained backend
transfer limits without adding controller-specific assumptions to GPT.
The entry arrays must agree and both must pass their CRC32. Recovery from a sole
good backup is deferred: inconsistent metadata fails closed.

Scratch storage is bounded to 16 KiB per array and 16 populated partitions.
Entry sizes are power-of-two multiples of 128 bytes. Nonempty entries require
nonzero unique GUIDs, ordered first/last LBAs within the usable range and no
overlap or duplicate unique GUID. Type/unique GUIDs and entry indices are retained.
Names are decoded from 36 UTF-16LE code units into bounded UTF-8; invalid surrogate
pairs are rejected and control characters sanitized. All entries are validated
before child devices such as `nvme0n1p1` are published. A publication failure
rolls back all children from that table.

`storage_image.py` produces primary/backup GPT, two partitions, deterministic
binary patterns at all data LBAs and a text marker at LBA500. The first partition
is 64–1023 and the second 2048–8127 of an 8192-block image. Native tests corrupt
signature/header CRC/array CRC, entry ranges, overlaps, UTF-16 and array addresses.
The guest tests perform reads at both partition ends and reject crossing the end.
There is no filesystem probing or mounting.
