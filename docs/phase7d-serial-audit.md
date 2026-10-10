# Phase 7D exact serial audit

The physical report proves serial authorization failed, but not which byte or
termination term failed. No serial authorization or normalization rule has
been relaxed or corrected without that evidence.

Production normalization reads ATA IDENTIFY words 10..19: 20 fixed bytes,
high byte followed by low byte per word. Only trailing ASCII spaces are trimmed.
Nonprintable bytes, including embedded ATA NULs, become `?`, not silent string
termination. The identity structure is zero-initialized before parsing. The
21-byte canonical serial buffer receives a terminating NUL at the trimmed
length, including index 20 for a full-width serial. Bytes beyond a shorter
serial's NUL may retain trailing spaces; comparison ignores those padding bytes.

The exact comparison advances while `n < 21 && expected[n] != 0 &&
expected[n] == observed[n]`. Acceptance requires nonempty input, `n < 21`,
`expected[n] == 0`, and `observed[n] == 0`. Thus all 20 characters and both
terminators must match. `sizeof` determines capacity only; it is not substituted
for string length. The comparison has been extracted into `ata_serial_compare`
with its exact boolean terms and stop index; production authorization consumes
its `match` result, and the diagnostic consumes the same result and trace.

A proven display bug was corrected: the old Serial length row reused the
overall serial predicate. Equal lengths could therefore display FAIL when a
character differed. Length PASS now means equal, bounded, NUL-terminated string
lengths. It cannot authorize a device: the exact serial predicate still must pass.

The new diagnostic prints expected/observed lengths, capacities, NUL indices,
all expected and canonical bytes with indices, the first mismatch, and the
individual comparison boolean terms. The byte report and final authorization
summary are printed last for physical-screen capture.

Host proof passed for the full-width real serial, poisoned output storage,
ATA byte order, all 20 single-byte mismatches, missing terminator, short/long
prefixes, trailing spaces, and embedded ATA NUL handling. QEMU proof passed for
matching serial, duplicate identity and a same-length last-byte mismatch:
index 19 expected 0x31 observed 0x30; Serial FAIL; Serial length PASS; count 0.
All virtual disk write/flush counters stayed zero and fixture hashes stayed
unchanged. The final image contains no write/flush/authorization/scratch or
confirmation implementation. The existing destructive image remains unchanged.

The physical byte discrepancy is still pending the new hardware report. No new
destructive image is permitted until physical serial and combined authorization
pass with exactly one complete match.
