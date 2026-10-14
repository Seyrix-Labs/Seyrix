# Preserved Phase 7D 4 KiB preparation deliverables

This directory retains the complete original preparation bundle in Git, independent of local ignored `build/` output. It contains both 128 MiB UEFI images, kernel ELFs/maps/profiles, exact source snapshot, original patch, deterministic payload, original host/QEMU evidence, manifest and all 734 file checksums. Sparse disposable QEMU fixture disks are not deliverables; their observed hashes/counters/logs are retained in the bundle.

Original archive SHA-256:

`e09fd420211c8c89f12b933e7b4db3c5900a231faa3ca07848c7f2057d0822af`

Read-only verification: `python3 tests/verify_patriot_4k_bundle.py --directory artifacts/phase7d-4k-20261014 --source-root .` from the repository root. This verifies every bundled file and current compiled sources, allowing Git's configured LF/CRLF checkout conversion only for PowerShell source comparison. Bundle bytes and hashes are never normalized.

Check with `sha256sum -c bundle.sha256` from this directory. Extract only into a regular workspace directory and run `sha256sum -c SHA256SUMS` from the extracted `seyrix-phase7d-4k-preparation/` directory. External `SHA256SUMS` is an unchanged copy of that **internal** checksum list; it is not a list of this enclosing directory's files. `review/SHA256SUMS` covers the separate final-review evidence.

The original report and manifest retain their original historical content, including the then-uncommitted source status and original build path. They are not updated to imply a later physical run or later tests. Current source, added success-path tests and final review are in the branch itself; see [final pre-execution review](../../docs/phase7d-final-preexecution-review.md).

Candidate image SHA-256: `b3d388ba36b4d44e4f585e467fb67ebf40b0816f8e6577f62df269cc3832afe2`.

Verifier image SHA-256: `0b2c9a08c5b8d7606be93b871558b8f16bd4a506a3b293e15d18cdedaaa7bd6a`.

**No physical write is authorized.** The candidate cannot be armed. The verifier cannot submit writes/flushes and cannot establish causal persistence without an independently bound successful-run commitment. The original source/image checksums are frozen; supplemental host tests do not activate or rebuild these images. No cleanup, reflashing, physical I/O or merge is part of preservation.
