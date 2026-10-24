# Development roadmap

## Current status — 2026-10-24 — authorized two-output QEMU preflight failed

One authorized BIOS/QEMU invocation on the pinned `max_outputs=2` profile
accepted its operation-4 read-only discovery grant, then stopped during guest
transport/output initialization. The guest reported scanout 0 only and failed
before stage-2 preflight. No operation-5 grant, START/COMMIT acknowledgment, or
resource/scanout command was issued. The attempt verdict is **FAIL — preflight
incomplete**; two-output QEMU behavior remains unverified. No retry was made.

The host-side Phase 9G.6A implementation remains verified. Phase 9G.6B has not
started. Further QEMU work is **NO-GO** until the missing second-head observation
is understood and the user gives new authorization. The partial evidence bundle
is `build/verification/phase9g6a/run-authorized-d58ac8e337354761b92914d99046b578/`.
See the [first authorized two-output QEMU attempt report](latest-2026-10-23-phase9g6a.md#2026-10-24--first-authorized-two-output-qemu-run-preflight-failed).

## Host-side readiness checkpoint — 2026-10-24

The bounded two-output operation-5 execution path is host-verified. The guest
holds at `TWO_OUTPUT_ARMED` until it verifies separate run/challenge/evidence-
bound signed START and COMMIT acknowledgments, and the host runner issues START
only after verifying the same-run read-only trace and unchanged QMP topology.
Host fault injection, authorization/preflight/completion verification, and the
existing authorized 9G.5E single-output BIOS/QEMU regressions passed. Independent
security review found no remaining blocker within the exclusive trusted-runner
model; the finite serial quiet-window cannot exclude later hostile input.

Recommendation: **GO for host-side execution readiness; NO-GO for actual
two-output QEMU mutation pending a fresh run-specific read-only preflight and
signed operation-5 grant.** At this checkpoint, no operation-5 grant or
two-output QEMU mutation had been run. Phase 9G.6B had not started. See the
[Phase 9G.6A execution verification and authorization request](latest-2026-10-23-phase9g6a.md#2026-10-24--bounded-two-output-execution-host-verification).

## Prior checkpoint — 2026-10-23

Phase 9G.6A is the latest verified checkpoint, limited to host-side foundation
work. Display Core and the VirtIO-GPU backend now track up to two outputs
independently, account resources per output, serialize commands through the
shared control queue, and distinguish output-local failure from device-wide
reset. Host regressions and the existing Phase 9G.5E single-head BIOS/QEMU
regressions passed. No two-output QEMU resource or scanout commands were run.
Recommendation: GO for this host-side foundation; NO-GO for actual two-output
QEMU validation pending a separate exact-scope signed grant and successful
host preflight. Phase 9G.6 is not complete and Phase 9G.6B is not approved.
Physical monitor presentation and VBlank are unverified. No physical disk,
physical GPU, or PCI passthrough was accessed.

See the [Phase 8B.5 physical USB preflight report](phase8b5-physical-usb-preflight-report.md)
for that phase's history. See [the current Phase 9G.6A report](latest-2026-10-23-phase9g6a.md)
for evidence, limitations, and the next-step decision. The previous untracked
Phase 9G.5E report remains preserved at `latest-2026-10-23-phase9g5d.md`.

## Delivered capabilities

- Phases 0–5C: x86-64 kernel foundations, memory protection, interrupts,
  scheduling, Ring 3 processes, syscalls, ELF64 userspace, read-only VFS,
  framebuffer TTY, keyboard input, libc, and shell.
- Phases 6A–6B.4: USB keyboard support, ACPI/APIC and PCI interrupt foundations,
  bounded USB2 hubs, keyboard routing, and hotplug.
- Phases 7A–7C.3: NVMe, AHCI, USB BOT, and VirtIO block reads; GPT and read-only
  FAT32 integration.
- Phases 7D–7F: bounded writable block experiments, power management, and
  physical boot stabilization. Physical writable-storage acceptance remains
  separate and pending.
- Phases 8A–8C: bounded isolated-QEMU writable filesystem formats.
- Phases 8D–8G: bounded process memory, native applications, graphics/input,
  and IPC features with single-vCPU QEMU acceptance.
- Phase 8B.5: isolated USB storage inventory and read-only preflight; physical
  target-specific inspection is still pending.

## Deferred work

Phase 8H security audit is pending. Physical USB target reads require independently
verified identity data and separate review. Physical writes, production writable
mounts, general POSIX compatibility, SMP, networking, dynamic linking, and a full
desktop environment are not established by the acceptance described here.

These phases describe repository evidence, not delivery promises. Consult the
current report and the retained technical specifications before planning work.

## Prior checkpoint — 2026-10-24 — Phase 9G.6A authorization preparation

The signed v3 grant schema, bounded command gate, and read-only two-head QEMU
preflight verifier are prepared. The existing authorized 9G.5D/9G.5E
single-output BIOS/QEMU regressions and permitted host tests passed. No
two-output QEMU resource or scanout commands were run. Recommendation: GO for
read-only two-head QEMU preparation; NO-GO for the first resource/scanout
mutation experiment until its dedicated bounded execution sequence is
implemented and independently reviewed. Phase 9G.6B has not started. See the
[2026-10-24 Phase 9G.6A authorization addendum](latest-2026-10-23-phase9g6a.md#2026-10-24--signed-two-output-authorization-preparation)
for the exact proposed grant, implementation evidence, tests, and security
review findings.
