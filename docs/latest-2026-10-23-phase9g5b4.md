# Seyrix Phase 9G.5B.4 — Evidence-Based BIOS Ownership Gate Correction

- **Date:** 2026-10-23
- **Status:** BIOS TCG ownership verifier passed with narrowly attributed status-zero callbacks. UEFI remains blocked.

## Recommendation

**BIOS ownership gate: GO for the tested read-only BIOS/TCG diagnostic profile.** The Standard VGA framebuffer ownership proof passes with the original pinned QEMU binary, and the three post-release status-zero callbacks are accepted only when their counts, ordering, source evidence, PCI state, and VirtIO-GPU state match the recorded attribution.

This result does not begin or authorize Phase 9G.5C. Phase 9G.5C remains unstarted and requires separate approval. **UEFI remains blocked** pending separate firmware and GOP ownership provenance verification.

## Correction and callback correlation

The production-gated Windows QEMU binary emits generic `virtio_set_status ... val 0` events without caller labels. The verifier does not infer a source from timestamps, pointer values, or a general `0→0` allowance. It pins the independent Phase 9G.5B.3 attribution evidence and correlates each generic callback by ordinal and unique trace anchors:

| Ordinal | Final B.4 raw trace | Required anchor and state | Independently attributed source |
|---:|---:|---|---|
| 1 | Line 2 | Captured `pre-vcpu-before-cont` initialization signature; status remains zero | Pre-vCPU `virtio-pci-qdev-reset` |
| 2 | Line 4 | Immediately follows the captured pre-vCPU trace, before any VirtIO-GPU PCI Command access; QMP starts prelaunch and later observes running | VM-state callback as QEMU enters running while the VirtIO backend remains stopped (`cpu=-1`, runstate 9, `running=1`, `backend_run=0`) |
| 3 | Line 879 | Follows the sole Command write `0x0000→0x0103` and the exact VirtIO-GPU BAR1/BAR4 mapping additions; BME remains clear | PCI Command-register handler clearing BME (`cpu=0`, runstate 9, status `0→0`, backend disabled) |
| 4 | Line 142395 | Final raw trace event after the guest completion marker and successful QMP stop; final QMP state is paused | VM-state callback on the diagnostic runner's QMP stop (`cpu=-1`, runstate 4, `running=0`, `backend_run=0`) |

The VM-state source label `virtio-vmstate-change-stopped` describes its stopped VirtIO backend branch. For ordinal 2, the VM itself is entering running state; the attributed arguments record `running=1` and runstate 9.

The verifier pins this source evidence in `CALLBACK_ATTRIBUTION_PROOF` and copies the proof into the run's `launch.json`, which is hashed by the run manifest. The evidence references the original-binary Phase 9G.5B.2 run and the independently instrumented Phase 9G.5B.3 run:

| Evidence | Identity |
|---|---|
| Original QEMU run | `eecbd902ab9843048769efa2e7ee9c52`; raw trace SHA-256 `20867255f6d74f468d2807dde52fab297640074a83864b02a75d5707e311ef90` |
| Instrumented attribution run | `dd79744fe19443de95f5be91cb87885a`; source commit `54e84cdc7af22e1b6f3f309fea25404fac17beec`; patch `build/verification/phase9g5b3/pinned-diagnostic-qemu/qemu-attribution-bdf.patch`, SHA-256 `49d8b5478cc1cdaa570c37d1f29909510fdf1a04493592507b25b6fef6e1167a`; instrumented QEMU SHA-256 `2a2ddd6a9976811137e42e8c395061cce2fd6aa0d56839a6a180803eca376b36`; raw trace `build/verification/phase9g5b3/run-dd79744fe19443de95f5be91cb87885a/qemu-trace.log`, SHA-256 `8f7f83be4cdc865a217750eb7dae0229c159d06c52c5da75594aac8a8e748105` |
| Final B.4 run | `35136c4e594041b4b9c2289612ac546f`; original QEMU trace callback lines 2, 4, 879, and 142395 |

The independent attribution run used the same diagnostic ISO, BIOS image, Standard VGA option ROM, q35 machine, and display topology. Its raw trace adds `virtio_pci_reset_trigger`, `virtio_status_attribution`, `virtio_status_context`, PCI-state, and queue-state records around the generic `virtio_set_status` calls; those records establish the source, CPU/runstate, PCI Command/BME, feature, and queue state for each ordinal. The attribution patch and trace are retained at the paths above for review. The generic callback ordinals match across the original and instrumented traces; the command and mapping sequence uniquely anchors ordinal 3, while the startup prefix and stopped-at-completion boundary anchor ordinals 2 and 4. Per-run line numbers can shift with unrelated trace activity, so the check uses these ordered anchors instead of assuming whole-trace line-for-line identity. The attributed Linux diagnostic binary and instrumented QEMU were not used for the B.4 gate run; B.4 used the pinned original executable hash listed below.

## Fail-closed checks retained

- The full trace must contain exactly four status callbacks for one stable VirtIO device instance: the one pre-vCPU initialization callback and the three listed post-release callbacks. All must report value zero. Extra, missing, malformed, reordered, or nonzero callbacks fail verification.
- The BME-clear callback requires exactly one VirtIO-GPU PCI Command write, preceded by a Command read of `0x0000`; its write value must be exactly `0x0103`. The subsequent reads must continue to show BME clear, and the callback must immediately follow the expected BAR mapping additions.
- The final callback must be the final trace event, follow the successful guest completion marker and QMP `stop`, and agree with the paused final QMP snapshot. Initial, live, final, and all 45 runtime QMP samples retain empty guest features and status, two unconfigured queues with zero ring addresses and in-use counts, `started=false`, and `vhost-started=false`.
- Any additional reset/status callback is rejected. VirtIO-GPU BAR writes, including modern status-register or queue-configuration writes, remain forbidden. Post-release feature callbacks, queue notifications, GPU commands or scanout events, and any observed Bus Master Enable are rejected.
- The existing pre-vCPU signature remains bound to the same run ID, initial raw QMP snapshot, and prelaunch trace hash. QMP/guest PCI identity and BAR agreement, stable Standard VGA BAR0 mapping, and non-overlapping VirtIO-GPU resources remain required.
- Firmware-era PCI configuration traffic remains separate from diagnostic-kernel counters. The QEMU trace records 136 PCI configuration writes; the diagnostic guest reports zero PCI-write attempts and zero active BAR probes. Those zero guest counters are not represented as zero firmware transactions.

The deterministic tests include a positive case for each permitted post-release callback and negatives for arbitrary, missing, duplicated, nonzero, and reordered callbacks; changed source hashes or expected device state; changed Command pre-state/value/final state; and altered QMP stop state. Existing negative cases continue to cover feature callbacks, status-register/BAR writes, queue configuration and notifications, GPU commands/scanout, BME, framebuffer ownership, mapping stability, BAR overlap, missing evidence, and replayed evidence.

## Final BIOS run evidence

The final bundle is `build/verification/phase9g5b/run-35136c4e594041b4b9c2289612ac546f/`. It was run with BIOS firmware, `pc-q35-9.2`, single-thread TCG, automatic devices disabled, no passthrough, and no host GPU acceleration. QEMU exited successfully, the guest reported `result=OK`, and the saved bundle independently reverified as `PASS`.

The original Windows QEMU executable SHA-256 is `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`; QMP reports version `11.0.50`, package `v11.0.0-12631-g54e84cdc7a`. The diagnostic ISO SHA-256 is `0a25e78827ad37679b95ef5452d9a4362f0026ae346572cd01fce82b778716a8`. BIOS `bios-256k.bin` SHA-256 is `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650`; Standard VGA option ROM SHA-256 is `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472`.

| Run-bound evidence | SHA-256 |
|---|---|
| `launch.json` | `3fb79c8194f83d190119a4656d873419b29d04449211da121a9a12e86eb6f4cd` |
| Initial QMP snapshot | `a39b56288296809c249f77365bc1cf18156b4a9e120158cf3110166e95272953` |
| Live QMP snapshot | `0a226954b7b75e392f7f3a4c2eab222e61eaeaff12c94d377d3fcd82c91bfdae` |
| Final QMP snapshot | `b9088821f5b4c1d366196c9710798028c8bbf3f7dfe7b6df95a7ff431cce79db` |
| Normalized QMP topology | `abd50c553e2ab192d82029db1ffd9a736bf0aeebe23b22ff9b321be68de1bacb` |
| Prelaunch trace | `dfe0bf13206775c073c45363a9ce82273366b1bc80e8534eef018c338d9877b3` |
| Diagnostic and full raw trace | `94a211fc23047d0db87f1ad0c20cb8c04bf43fd7bcdd0658cda637f1f8d7c493` |
| Guest observations | `2d71cda9cf24b1b6b51d4d543b1b805e06882dd66e9298fa2ba2929270cad535` |
| Guest serial log | `12f37579f0501091eb141b686de1f46c2ede57a66dfba661b80f89d0c0930f59` |
| Build marker | `90dd763c7ac2fd0dd909124024651c67858dfc179e3386785d5f073c9027294f` |
| Kernel map | `0fde908119ec6abeb3495882a0ad7ccf30288cc9aea393c4f14edd91d28ba25a` |
| Verification result | `87b86934f1e89b88813daad6f3897ab31fb71f8ca3172c6fdc35eff8a5705faa` |
| Run manifest | `af9ad50c4eec34bfd209425a4f7fde8886d5f7103132cf0198ec84360a8472f6` |

QMP initial, live, and final snapshots identify the same Standard VGA device at `0000:00:02.0` and VirtIO-GPU at `0000:00:03.0`. Live and final VGA BAR0 are `0xfd000000 + 0x01000000`. Limine reports a single 1280×800×32 framebuffer at `0xfd000000`, pitch 5120, size 4,096,000 bytes, ending at `0xfd3e8000`, entirely within VGA BAR0. VirtIO-GPU BAR1 is `0xfebf1000 + 0x1000` and BAR4 is `0xfe000000 + 0x4000`; neither overlaps the framebuffer. The trace adds VGA BAR0 once and does not remove it. QMP and passive guest BAR observations agree.

The trace contains one prelaunch `virtio_gpu_features virgl 0` event and no post-release feature callbacks, GPU command/scanout events, queue notifications, or writes into the VirtIO-GPU BARs. The Command register was read twice; all observed values have BME clear. QMP confirms zero negotiated guest features, empty status, unconfigured queue rings, no in-flight queue elements, and stopped VirtIO/vhost backends.

## Verification, limitations, and preserved scope

- `python -m py_compile tests/phase9g5b_ownership.py tests/phase9g5b_ownership_test.py` — passed within the workflow.
- `python tests/phase9g5b_ownership_test.py` — **53 tests passed**. Coverage includes rejection of an unexpected extra VirtIO device in every QMP snapshot.
- `scripts/Phase9G5B.ps1 -TimeoutSeconds 90` — **passed**; built the isolated read-only diagnostic, ran BIOS/TCG on the original pinned QEMU binary, saved the run-bound evidence, and independently reverified the bundle.

Earlier B.4 workflow attempts were rejected during development: `cb79230c1ec7479598bb48d5cacef0db` exposed overly broad PCI offset matching and a package-field mismatch; `f5c8d04a6c87479391044a8ada70303a` passed but preceded the final QMP device-count tightening. Those bundles remain available. The final 53-test workflow run reported above includes the completed verifier correction and all final checks.

This QEMU trace set has no generic PCI DMA transaction event. The evidence shows no enabled VirtIO-GPU queue-DMA or scanout path: BME stays clear, features/status remain empty, queue addresses and in-use counts remain zero, and there are no VirtIO-GPU BAR writes, notifications, or commands. It does not claim a direct system-wide proof that no DMA transaction of any kind occurred.

UEFI was not booted. The run records UEFI code and variables firmware hashes (`33090cc07675baa5190d9f1e84bf5176b33bcbfa9bacac522961150cdb6dbb2a` and `5d2ac383371b408398accee7ec27c8c09ea5b74a0de0ceea6513388b15be5d1e`), but the firmware volume remains opaque and GOP-to-PCI ownership provenance has not been separately established. Keep UEFI blocked.

No production VirtIO-GPU driver was initialized, Aero was not modified, and no physical hardware or disks, passthrough, or Phase 9G.5C work were used. The prior untracked B.2 and B.3 reports were committed locally as `96c0274` and `88b1c86`, then moved to [the preserved B.2 report](phase9g5b2-report-2026-10-23.md) and [the preserved B.3 report](phase9g5b3-report-2026-10-23.md). These commits were not pushed. This B.4 report is the sole active `latest-*` engineering report.
