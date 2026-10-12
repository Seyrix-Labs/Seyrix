# Phase 8D final acceptance

Date: 2026-10-11. **Status: COMPLETE for bounded single-vCPU QEMU acceptance.**

| Criterion | Status | Evidence |
| --- | --- | --- |
| 1. Existing architecture audited | PASS | Source-based audit written before implementation |
| 2. Safe mapping/unmapping | PASS | 32-region/1024-frame bounds, 100 reuse cycles, real 0–7-frame exhaustion/rollback, zero fill and exact recovery |
| 3. Permissions and isolation | PASS | Anonymous RO write error 7, NX execution error 21, active protect/unmap, private-frame and existing Ring3 cross-process/kernel probes |
| 4. User fault containment | PASS | Exact PF addresses/errors, guards, subsequent 100 process cycles; kernel fault/DF/WP/NX fatal regressions |
| 5. Usercopy and lifecycle | PASS | Three-page copies, readonly destinations and invalid-tail atomicity; normal/fault/forced exit, process/fd/parent recovery and four real blocked-worker cases |
| 6. QEMU and relevant regressions | PASS | Final 64/128/256 MiB matrix, complete Phase0–5C chain, Phase8C persistence/live interruption, FAT32 host and BIOS/UEFI power checks |
| 7. Storage/production safety | PASS | Physical writer refusal, physical-block host contracts, protected-image hashes and final ordinary-ISO write rejection; SXFS/test fixtures absent from ordinary map |

See [report](phase8d-report.md), [audit](phase8d-memory-process-audit.md) and
[design](phase8d-design.md). No skipped or historical-only result counts as
new verification. No physical hardware validation is claimed.

The full `tests/Phase8D.ps1` run exited 0. After final test hardening,
`tests/Phase8D.ps1 -SkipRegression -EvidenceName phase8d-final` also exited 0
with PMM baseline/final pairs **14994/14994, 31345/31345, 64047/64047**.
The skip flag is supported by the separately completed full regression run;
it is not counted as another full regression. Supplemental `Fat32Host.ps1`
and final `Phase8CQemu.ps1 -Production` exited 0. Machine-readable final
acceptance is `build/verification/phase8d-final/acceptance.json`; final source,
binary, ISO, command, process exit and memory evidence is retained alongside it.

Eager allocation, exact whole-region kernel interfaces, 4 MiB user payload,
32 regions, 12 process slots and existing single-page user stacks remain explicit
bounds. Demand paging, SMP, side-channel defenses, larger executable-loading
features, GUI/Wine/networking and physical validation are outside this accepted
scope. Phase8E remains unstarted. Phase8A/8B's complete suites and unrelated
Phase6/7 peripheral suites were not separately rerun; exact executed regression
scope is in the report.
