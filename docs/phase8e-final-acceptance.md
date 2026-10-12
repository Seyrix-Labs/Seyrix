# Phase 8E final acceptance

Date: 2026-10-11. **Status: COMPLETE for bounded single-vCPU QEMU acceptance.**

| Criterion | Status | Evidence |
| --- | --- | --- |
| Existing infrastructure audited | PASS | Preimplementation source audit and Phase8D documents |
| Independent ELF64 through VFS | PASS | App-only build, exact archive bytes, three QEMU profiles |
| Native runtime | PASS | Production CRT/libc, BSS/data, console/file syscalls in Ring 3 |
| Arguments, exit and shell | PASS | Maximum vector, status 23, 24 waits/profile |
| Malformed files and faults contained | PASS | 44 host cases, denied/missing/bad files, child UD2 containment, 440 live-parent rejection checks/profile |
| QEMU and relevant regressions | PASS | Full configured regression chain plus corrected final native and memory matrices |
| Physical storage and ordinary build safety | PASS | Writer fence and storage regressions, restored ordinary ISO protection, unchanged protected virtual disk hashes |

Final native PMM pairs are 14968/14968, 31319/31319 and 64021/64021.
Each profile created, terminated and reaped 466 processes, completed 24 waits,
contained one fault, and ended with zero process slots, handles and invariant
failures, three kernel thread slots and shell status 0. Final memory pairs are
14992/14992, 31343/31343 and 64045/64045.

The full invocation in `build/verification/phase8e` and `phase8d-8e` passed with
fullRegressionExecuted=true. Corrected final runs in `phase8e-final` and
`phase8d-8efinal` passed with fullRegressionExecuted=false; their role is final
native/memory confirmation, supported by the separately completed full chain.
Aggregate evidence is `build/verification/phase8e-final/final-acceptance.json`.
Source hashes match, PowerShell 5.1 app rebuild is byte-identical, ordinary ELF
and all 13 archive records pass inspection, and git diff --check passes.
Prior evidence remains under `phase8e/prior-acceptance`; historical acceptance
documents and existing unrelated changes remain preserved.

Acceptance is limited to the configured single-vCPU QEMU scope. Optional new-app
SXFS deployment and physical hardware testing are not claimed. Physical storage
protections remain intact and Phase8F remains unstarted. See the
[engineering report](phase8e-report.md), [design](phase8e-design.md) and
[application development guide](native-application-development.md).
