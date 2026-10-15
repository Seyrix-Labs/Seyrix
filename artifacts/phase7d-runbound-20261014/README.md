# Phase 7D run-bound activation deliverables

The complete `seyrix-phase7d-runbound.tar.gz` bundle retains all four tested/built UEFI images, kernel ELFs/maps, exact compiled source snapshot, patch, inactive reservation, engineering report, manifest, host and QEMU logs/statistics and checksums. It contains virtual commitments only. Source, protocol, tools and tests also live directly in the branch.

Run `sha256sum -c bundle.sha256` in this directory. Extract to a regular workspace directory, then run `sha256sum -c SHA256SUMS` inside `seyrix-phase7d-runbound/`. The enclosing `SHA256SUMS` is a copy of the internal checksum list; it describes bundle contents, not this enclosing directory. `verification.json` records separate archive/patch preservation checks.

**Do not execute a physical write merely because these tests passed.** Release binaries start disarmed but contain the gated activation path. They require independently verified boot-media/image correspondence, fresh physical identity/GPT/baseline clearance, exclusive scratch ownership and explicit current-run operator approval. Fixture binaries use a different serial and must never be flashed as physical test media. The separate verifier has no write/flush submission path and requires an operator-attested successful-run commitment.

See [engineering report and exact future execution procedure](../../docs/phase7d-runbound-activation.md). Old preparation deliverables remain frozen under `artifacts/phase7d-4k-20261014`; this bundle does not change their checksums or claim physical results.
