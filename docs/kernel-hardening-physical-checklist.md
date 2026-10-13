# Kernel hardening: non-destructive physical acceptance

Status: NOT RUN. No physical evidence was supplied on October 13, 2026.
Host tests named Physical use mocks/refusal fences; QEMU is not physical evidence.

Use a designated test machine and already prepared boot media. This checklist
does not authorize imaging, formatting, repartitioning, erasing or writing any
physical disk. Disconnect internal storage where practical; otherwise require
verified hardware write protection before attaching real storage. Do not mount
writable filesystems. Do not use destructive/authorization diagnostic builds.

Record the exact commit, kernel/image SHA-256, build options, machine/CPU,
firmware version, Secure Boot setting, controller IDs, RAM, USB topology and
serial output. Preserve photos/video and timestamps alongside the observations.
Stop on unexpected disk-write requests, panic, stuck input or uncertain device identity.

| Check | Expected result | Evidence required | Status |
|---|---|---|---|
| UEFI boot | Explicit UEFI path reaches the shell without fallback or panic; Secure Boot trust is not provisioned by this project | Firmware selection, serial log, image hash | NOT RUN |
| Framebuffer | Legible boot output and shell; no corrupt pitch, clipping or loss of serial fallback | Photo and framebuffer/boot markers | NOT RUN |
| USB keyboard | `help`, `echo hardware-check`, editing/backspace and repeated typing work without stuck/repeated keys | Input/output video, controller/topology log | NOT RUN |
| Interrupts/timer | Timer progress and responsive input/idle resume; no interrupt storms, routing failures or scheduler panic | Serial counters/markers from a separately reviewed regression image; idle/input evidence | NOT RUN |
| ACPI status | `power status` reports validated tables and available or explicitly unsupported mechanisms | Full output; availability is not battery telemetry or proof of S5/reset | NOT RUN |
| Storage discovery | `storage` reports stable controller/device identities; no writable mount or disk mutation | Write-protection evidence, inventory, controller errors/timeouts; omit disks if protection cannot be established | NOT RUN |
| Shutdown | With no writable storage attached, `shutdown` produces actual power-off or reports refusal/failure and safely halts | External observation and final quiescence/ACPI serial checkpoints | NOT RUN |
| Reboot | With no writable storage attached, `reboot` performs an observed reset or reports failure and safely halts | External observation and final reset checkpoints | NOT RUN |

Reboot and shutdown run on separate fresh boots. A command returning, an issued
register write or a QEMU event cannot establish physical power success. Do not
count a safe halt/refusal as a successful physical reset or power-off. Do not
use `fsformat`, `fsmount`, `mount`, `put`, `create`, `mkdir`, `rm`, `truncate` or
physical write tests. Storage discovery alone is sufficient for this checklist;
extended physical read testing requires its own reviewed read-only procedure.

Merge gate: a human reviewer must assess the logs and each result, record any
unsupported controller/firmware behavior, and explicitly accept remaining risks.
FPU/SIMD context switching remains deferred; do not enable extended state or SMP
during this acceptance milestone.
