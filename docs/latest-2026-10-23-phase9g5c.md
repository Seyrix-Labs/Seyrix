# Seyrix Phase 9G.5C - BIOS-Only Production VirtIO-GPU Integration

**Completion date:** 2026-10-23
**Recommendation:** **BIOS default-off and fail-closed baseline: GO. Production VirtIO-GPU activation and the next integration stage: NO-GO.**

The ordinary production kernel now links the existing Phase 9G.2 VirtIO-GPU 2D backend. Explicit opt-in is restricted to the tested BIOS/q35/TCG profile and performs passive identity, PCI resource, and Standard VGA framebuffer checks. The production guest still cannot authenticate the host's fresh same-run QMP and trace evidence. The opt-in therefore stops before active PCI configuration writes or BAR sizing/mapping, queue setup, feature negotiation, Display Core registration, or GPU commands. Host evidence is retained for review and is not sent as authorization. This is the required fail-closed result, not a successful GPU activation.

## Scope and implementation

- The production build links `virtio_gpu.c` and `virtio_gpu_protocol.c` only for the ordinary production profile. The isolated VirtIO-GPU test build retains its test macro; storage and other diagnostic builds exclude the production driver. A Phase 7A diagnostic build was checked and its link map contained no `virtio_gpu_init`.
- Activation is default-off. It requires `fw_cfg` opt-in `opt/org.seyrix/virtio-gpu/enable=1`, a BIOS boot, the exact `bios-pc-q35-9.2-tcg-single-v1` profile, QEMU TCG detection, and a run ID. These values identify the requested profile but are not cryptographic host evidence.
- Before the gate, the guest uses passive PCI discovery. It checks the VirtIO-GPU identity at `0000:00:03.0`, Standard VGA at `0000:00:02.0`, exact supported GPU BAR1/BAR4 extents, PCI Command `0x0103` with Bus Master Enable clear, and the unique Limine framebuffer mode and stable mapping. QMP and guest observations must agree. The GPU BARs do not overlap the framebuffer.
- The existing Standard VGA/Limine framebuffer and GFX/Aero path remain in place. No automatic display ownership transfer or Aero migration occurs. The pinned BIOS trace's Standard VGA writes and transient legacy/ROM mapping activity are checked against the exact setup sequence; no Standard VGA PCI write or mapping update is accepted after the ownership gate. BAR0 remains at `0xfd000000` with a 16 MiB extent, containing the 1280x800x32 Limine framebuffer (pitch 5120, 4,096,000 bytes).
- Device and output registration now publishes atomically under the Display Core lock. Capacity failure leaves neither a partial device nor a partial output. Session quiescence retires the queue; the next authorized submission re-arms transport before use. Failure and uncertain completion disconnect the output and retain DMA quarantine rules.
- Test instrumentation and fault hooks remain outside the normal production build. The production build marker reports `production_virtio_gpu_linked=true`, `activation_default_off=true`, `secure_host_attestation_supported=false`, `explicit_opt_in_fails_closed=true`, and `active_gpu_initialization_enabled=false`.

The backend is **not registered** by the production BIOS runs in this phase: the guest cannot validate authenticated host evidence, so the active initialization path remains unreachable. Host driver tests validate registration, atomic rollback, and repeated sessions, but do not replace a production QEMU run after a secure grant.

## Generic callback correlation

The original pinned QEMU binary emits generic `virtio_set_status` events without source-specific labels. The verifier correlates them to the independent Phase 9G.5B.3 attribution evidence by requiring the same pinned QEMU/BIOS/VGA-ROM profile, exactly four ordered status callbacks for one stable device instance, run-bound QMP snapshots and trace hashes, and these unique same-run anchors:

| Ordinal | Final opt-in trace line | Required same-run anchor | Independently validated source |
|---:|---:|---|---|
| 1 | Prelaunch line 2 | Exact pre-vCPU reset signature before `cont` | VirtIO PCI qdev reset |
| 2 | 4 | Immediately follows the captured prelaunch trace; QMP transitions prelaunch to running before vCPU execution; backend remains stopped | VM-state callback while the VirtIO backend is stopped (`running=1`, runstate 9, `backend_run=0`) |
| 3 | 881 | Sole GPU Command write `0x0000 -> 0x0103`, immediately followed by the exact QMP BAR1/BAR4 mapping additions; BME remains clear | PCI Command handler's BME-clear callback (`status 0 -> 0`, backend disabled) |
| 4 | 143491 | Final status callback after guest shell completion and successful QMP stop; final QMP state is paused | Diagnostic runner's QMP stop while the VirtIO backend is stopped |

All four callbacks report status zero. The verifier accepts no arbitrary no-op callback: it pins the original-binary run (`eecbd902ab9843048769efa2e7ee9c52`, trace SHA-256 `20867255f6d74f468d2807dde52fab297640074a83864b02a75d5707e311ef90`) and the independently instrumented attribution run (`dd79744fe19443de95f5be91cb87885a`, trace SHA-256 `8f7f83be4cdc865a217750eb7dae0229c159d06c52c5da75594aac8a8e748105`). The attribution patch was based on source commit `54e84cdc7af22e1b6f3f309fea25404fac17beec` and has SHA-256 `49d8b5478cc1cdaa570c37d1f29909510fdf1a04493592507b25b6fef6e1167a`. Ordered callback ordinals, exact PCI write/mapping anchors, run-state snapshots, and final-stop placement are rechecked on the original binary in each fresh run.

Any additional reset/status callback, nonzero callback, changed ordering or device instance, VirtIO status-register write, feature negotiation, queue setup/notification, GPU command, scanout change, unexpected bus mastering, altered VGA mapping, or unexplained PCI transaction rejects the bundle. The Phase 9G.5B.4 53-test suite remains green.

This is a host-side evidence correlation only. The guest has no pinned verification key or signature implementation and cannot authenticate the local verifier/QEMU evidence. The run-bound serial challenge is used only to resume ordinary boot after capture; the guest logs `reason=normal-boot-only` and unconditionally returns false before active GPU registration. A boot flag, profile string, run ID, or nonce is not treated as ownership authorization.

## Production BIOS QEMU results

Command: `tests/Phase9G5C.ps1 -TimeoutSeconds 90`. It rebuilt the ordinary production kernel and ISO, ran all three scenarios with the original pinned QEMU executable, and independently reverified each evidence bundle.

| Scenario | Run ID | Result | Bundle |
|---|---|---|---|
| GPU absent, opt-in absent | `8f3b646fa5ba48bd852fef0667c6bbd1` | PASS; normal shell reached, no gate or GPU backend | `build/verification/phase9g5c/run-gpu-absent-8f3b646fa5ba48bd852fef0667c6bbd1/` |
| GPU present, opt-in absent | `70dedd1e055849aa93f06cf3621a74da` | PASS; normal shell reached, GPU activation stayed disabled | `build/verification/phase9g5c/run-present-disabled-70dedd1e055849aa93f06cf3621a74da/` |
| GPU present, explicit opt-in | `da88caabf0eb45fcb3aeb994f0f93df5` | BLOCKED; fresh host evidence verified; guest rejected activation because authenticated evidence verification is unavailable | `build/verification/phase9g5c/run-present-opt-in-da88caabf0eb45fcb3aeb994f0f93df5/` |

The opt-in guest record bound run ID `da88caabf0eb45fcb3aeb994f0f93df5` and nonce `0xcf54be0bedde8f97` to BIOS profile `bios-pc-q35-9.2-tcg-single-v1`. It observed GPU `1af4:1050`, class `0x03`, BDF `0000:00:03.0`, BAR1 `0xfebf1000`, BAR4 `0xfe000000`, and Command `0x0103`. It observed Standard VGA `1234:1111`, BDF `0000:00:02.0`, BAR0 `0xfd000000`, and the validated Limine framebuffer mode. It emitted `SEYRIX_GPU_GATE_BLOCKED reason=secure-host-attestation-unavailable`, then accepted only the verifier's non-authorizing normal-boot continuation. There was no permit accepted, GPU result/registration, feature negotiation, queue configuration, queue notification, GPU command, or scanout change.

On the opt-in run, the trace counted 136 PCI configuration writes before the ownership marker and 16 production-kernel writes after it. The exact pinned firmware sequence contained 19 VirtIO-GPU writes and 21 Standard VGA writes. The default-off paths have no preinitialization gate, so the verifier deliberately leaves an all-device firmware/kernel split unavailable there; their per-device firmware sequence counts remain separate.

### Run-bound identity and hashes

All three runs used the original, unmodified Windows QEMU binary: SHA-256 `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`, QEMU version `11.0.50`, package `v11.0.0-12631-g54e84cdc7a`; machine `pc-q35-9.2`; single-thread TCG; BIOS firmware; no passthrough or host GPU acceleration. Firmware hashes were BIOS `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650` and Standard VGA ROM `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472`. The production ISO SHA-256 is `45043948959ebeec72b09ad31bf967d87c9bba36ed49a36d4ee0fbe01b31bacc`; the saved production marker SHA-256 is `c45274bf12f7e9fd329983e88992c1add4a0617fc90c0fde1f865c03b6caf4be`; the kernel map SHA-256 is `0d6b9c6f2a4fb19f6ba9e116c7d4698a4fef56108398d35d06ae02af76c09410`.

The opt-in evidence-only proof SHA-256 is `76ad6a0bcd502984cf2527414a5e257993af7ff5407f8503d298b0b85dbdcffd`; the saved `ownership-proof.json` SHA-256 is `a23edd80f2c33256d8fb8c880ff9f438fdaf97b6217cad7dbc36b1170c883783`. The raw saved evidence-file hashes from the independently verified manifest are:

| Evidence | SHA-256 |
|---|---|
| Initial QMP snapshot | `c3a8e265ab0c8fda0388b4ae8372f73847251ceb8414e08b1e7a4ceaf6ece2e0` |
| Gate QMP snapshot | `809d6afffb63fc66df5ebe7cce2637427e82fd7181d9e52cd7a7824cb18c17e2` |
| Live QMP snapshot | `809d6afffb63fc66df5ebe7cce2637427e82fd7181d9e52cd7a7824cb18c17e2` |
| Final QMP snapshot | `35aaa2371fc524e1862e77492d9abaa6563a75fb61db1d30988a14c53c5b9a9c` |
| Prelaunch trace | `a4225ec9f4ee702ef1f27903f16e5587f8658a537ba9a0338413fa11fdca6f26` |
| Gate trace | `d548bab22cb675f9109c78889f59cec5f2b6ab89ebaebe13316156f67741c9d9` |
| Full QEMU trace | `5863efa720bc9671f1a4c09d7bbc57773860f58e25b8fc0bc54a946db9b472e7` |
| Guest observations | `450409cb4602e57cdf15a200dec18d80623f07b5f1bdd3ebc6246c776396a1c0` |
| Guest serial log | `0ece54494a15da8fae679bb49015c4007a4fd31e1e1c78dabce4697cd1f11f33` |
| Launch record | `f9c55ba1a7ce8aaeb7408139a8b7e1ddfc0154ab744cec3f5965970dd682dcf7` |

Each run bundle also retains its launch record, raw and normalized QMP snapshots, guest serial and observations, QEMU log, trace-event list, prelaunch/gate/full traces, ownership proof, build marker, and kernel map. The manifest independently checks the byte hashes of those files. The proof additionally hashes canonical QMP JSON and LF-normalized trace bytes, so those proof digests differ from the manifest's hashes of the saved files on Windows.

UEFI status is BLOCKED and no UEFI boot was attempted. Separate firmware and GOP provenance remains outstanding.

## Tests actually run

- `python tests/phase9g5c_ownership_test.py`: **11/11 passed**. Includes positive opt-in evidence-only and default-off cases; negative mutations for callback ordering/count/status/source, stale run/challenge, PCI Command/BME values, extra firmware writes, VGA moves/writes, BAR bounds/identity, QMP stop stage, queues, notifications, GPU commands, scanout, MMIO, and unauthenticated permit attempts.
- `python tests/phase9g5b_ownership_test.py`: **53/53 passed**.
- `tests/Phase9G5C.ps1 -TimeoutSeconds 90`: build and all three production BIOS QEMU cases passed their expected verdicts; all bundles independently verified.
- `tests/VirtioGpuDriverHost.ps1`: passed lifecycle, allocation rollback, fragmentation, reset-timeout quarantine, backend teardown, repeated session acquisition/release, process teardown/fault paths, and atomic registration-capacity rejection. Its host fault harness includes allocation failures at zero/one/late allocation, uncertain DMA quarantine, bad fence/used ID, duplicate completion, held-late completion, and process exit during attach. These host tests do not establish a production-QEMU initialization grant.
- `Pci.ps1`, `DmaHost.ps1`, `DisplayHost.ps1`, `VirtioGpuProtocolHost.ps1`, `StorageHost.ps1`, `VirtioHost.ps1`, `UsbTopology.ps1`, `Phase8FHost.ps1`, and `Phase9AHost.ps1`: all passed. Coverage included PCI passive discovery and BAR rollback, DMA pin/quarantine, Display ABI v1/v2 and quotas, 270 VirtIO lifecycle cases, USB/xHCI/storage/process cleanup, and Aero production behavior.
- `UsbNegative.ps1`: all six BIOS QEMU cases passed (BAR, reset, CNR, capability, command error, completion timeout). Each had bounded rejection, DMA rollback/accounting, and a surviving shell.
- Read-only virtual-storage BIOS QEMU regressions passed: Phase 7A NVMe at 512-byte and 4096-byte sectors, and Phase 7C.3 VirtIO storage lifecycle at 512-byte sectors. No physical disk was accessed. One early invocation used the normal ISO with a Phase 7A-only runner and timed out waiting for that profile's marker; the correctly isolated Phase 7A and Phase 7C.3 runs passed.
- A Phase 7A diagnostic build was verified to exclude `virtio_gpu_init`; the final ordinary production build and ISO were restored and used for the final Phase 9G.5C bundles.

Intermediate Phase 9G.5C verifier iterations were rejected while tightening serial-record completion, PCI offset matching, and VGA BAR event handling. No permit was sent in those runs. The final run described above passed the verifier with the stricter checks.

## Limitations and decision

The host can validate the fresh evidence, but the guest cannot authenticate it. The same-run QMP/trace proof is therefore not a safe authorization channel to production code. The signed evidence format, pinned guest trust key, and guest signature verifier do not exist in this build. A plain `fw_cfg` flag, run ID, profile, serial message, or challenge cannot close that trust gap. Since this proof is a required precondition for active GPU initialization, the driver remains unreachable in the production opt-in path.

**BIOS-specific decision:** GO for ordinary BIOS boot with VirtIO-GPU absent or present-but-disabled, and GO for the verified fail-closed opt-in behavior. **NO-GO for production VirtIO-GPU initialization and NO-GO for the next integration stage** until authenticated same-run evidence can be verified inside the guest and the production QEMU initialization/failure matrix can run behind that verifier. Low-memory, reset-timeout, uncertain-DMA, malformed-response, and repeated-session behavior passed host fault tests, but active initialization and those failure paths were not exercised on the production BIOS QEMU kernel because the gate correctly stopped first.

No UEFI, physical GPU, PCI passthrough, physical disk, or Phase 9G.6 work was performed. Phase 9G.6 was not started.
