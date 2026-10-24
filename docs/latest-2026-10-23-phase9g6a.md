# Seyrix Phase 9G.6A — Multi-Output Foundation

**Date:** 2026-10-23  
**Result:** Host-side implementation and regressions passed. **GO for the bounded host-side foundation. NO-GO for actual two-output QEMU validation.** Phase 9G.6 is not complete, and Phase 9G.6B is not approved.

## Decision

| Area | Result | Evidence and boundary |
|---|---|---|
| Display Core and VirtIO-GPU host foundation | **GO** | Independent per-output state, generations, accounting, completion attribution, shared-queue serialization, failure containment, and DMA cleanup passed host regressions. |
| Existing Phase 9G.5E one-head BIOS/QEMU regressions | **GO for the exact pinned profile and existing scopes** | The full preserved suite passed. The guest enumerated only VirtIO-GPU scanout 0. The separate Standard VGA and VirtIO-GPU QMP device targets are not two VirtIO-GPU heads. |
| Two-output QEMU resource or scanout commands | **NO-GO / not run** | The existing signed v2 grants do not bind an output count or exact head set. No new two-output command was issued. A new exact-scope signed grant and successful host preflight are required. |
| Phase 9G.6 completion and next phase | **Not complete / not approved** | This checkpoint is host-verified only for two-output behavior. It does not authorize Phase 9G.6B. |

No physical GPU, physical disk, PCI passthrough, UEFI, Aero, mirroring, hotplug, or extended layout testing was performed.

## Implementation

Display Core can atomically register a bounded set of outputs for one device. Each output retains its own generation, session, active buffer, pending submissions, and allocated-byte ledger. V1 behavior remains available through the existing one-output registration entry point. Buffer ownership remains tied to its session/output, stale generations are rejected, and backend completions must identify the output they belong to. Output-local disconnects only invalidate that output; device-wide failure invalidates every output owned by the device.

The VirtIO-GPU driver now keeps the control queue, DMA queue regions, fence sequence, and resource-ID allocator at device scope, with independent scanout, resource, byte, session, active-buffer, and scatter/gather backing state for up to two outputs. A single gate serializes complete command transactions through the shared VirtIO control queue. An output session teardown clears and retires that output's resources while retaining the shared queue. Queue, fence, malformed-response, or reset failures remain a shared device failure; uncertain device-owned memory is retained or quarantined until reset establishes quiescence.

Discovery copies the validated display-info response before issuing EDID commands, because EDID reuses the shared response DMA buffer. A malformed EDID/queue response that makes the transport unhealthy aborts discovery instead of publishing a partially discovered device. A valid output-local device error can still skip that output while the shared transport remains healthy.

The Standard VGA and Limine framebuffer paths were not changed. Phase 9G.5E authorization remains bounded to its previously tested one-head path; host test macros do not grant production authorization.

## Files changed for this checkpoint

- `kernel/include/seyrix/display_abi.h`, `kernel/include/seyrix/display.h`, `kernel/drivers/display.c`, and `kernel/drivers/display_mock.c`: output quotas, batch registration, completion attribution, output-local accounting, and device-wide failure fan-out.
- `kernel/drivers/virtio_gpu.c`: per-output state, serialized shared-queue operations, output-local teardown/failure handling, and safe multi-head discovery.
- `tests/display_host.c`: Display Core two-output quotas, ownership/generation isolation, completion routing, local/shared failure, registration atomicity, and repeated setup/teardown coverage.
- `tests/virtio_gpu_driver_host.c`, `tests/virtio_gpu_driver_host.h`, and `tests/virtio_gpu_driver_host.py`: staged two-output driver host model, real concurrent callback contention, DMA ownership assertions, and malformed second-output EDID regression.
- `docs/native-display-api.md`, `docs/roadmap.md`, and this report: permanent contract and current checkpoint evidence.

The existing untracked `docs/latest-2026-10-23-phase9g5d.md` contains the prior Phase 9G.5E report. It was preserved unchanged as required for uncommitted reports; it was not moved or deleted. The repository therefore temporarily contains both the preserved prior `latest` report and this new active report until the prior content is safely committed.

## Subagent reviews

- **Architecture:** Confirmed the Display Core contract can represent independent output handles, modes, generations, sessions, and resource accounting. Registration must publish all outputs atomically. Since VirtIO-GPU exposes one shared control queue and request/response DMA buffers, backend operations need full transaction serialization; a device reset is a shared failure domain. Standard VGA/Limine fallback remains separate.
- **Driver:** Reviewed singleton versus per-output state and shared-queue behavior. The harness now stalls a command until a second output is actually waiting on the queue gate, then checks serialized queue indices/fences and output/resource attribution. Existing one-output lifecycle coverage remains in the suite.
- **Testing:** Added Display Core and driver host regressions for per-output quotas, cross-output access rejection, stale generations, completion attribution, independent failures, shared reset, repeated setup/teardown, and DMA cleanup. The testing agent ran the Display Core suite successfully.
- **Security:** The first independent review found that malformed EDID after a previous head could be treated as a local skip even after `issue_command` had failed the shared transport. The driver now aborts discovery in that state. The follow-up review also caught that EDID overwrote the shared display-info response before later heads were enumerated; discovery now snapshots that response, and the regression covers both conditions. The fresh review found no remaining definite cross-output ownership or DMA-lifetime blocker and returned **GO for host-side 9G.6A, NO-GO for two-output QEMU**. It explicitly treated host mocks as non-QEMU evidence.

## Verification run

- `tests/VirtioGpuDriverHost.ps1` under the bundled PowerShell 7: **exit 0**. Covered production-driver lifecycle/allocation rollback/fragmentation/reset-timeout quarantine; Phase 9G.5E malformed responses, OOM, queue corruption, late completions, repeated resource lifecycle; two-output quota/ownership/generation/completion isolation; actual shared-queue contention; local-error isolation; device-wide queue-corruption reset; and teardown/re-setup. The malformed second-head EDID case verified that only scanout 0 was locally discovered, no output handles were published, and the shared reset released DMA safely.
- `tests/DisplayHost.ps1` under the bundled PowerShell 7: **exit 0**. Covered ABI v1 compatibility, v2 capabilities/modes, quotas, 4K triple-buffer accounting, lifecycle/events, teardown, and PMM recovery, including the new Core output-isolation assertions.
- `tests/Phase9G5E.ps1 -Python <bundled Python> -TimeoutSeconds 120`: **exit 0**. It rebuilt the canonical production kernel and `build/seyrix.iso`, then ran the preserved Phase 9G.5D cases, GPU-absent, invalid resource/scanout signatures, resource-only, and separately authorized scanout cases. The authorization checks passed 19 negative grant cases and rejected 9 disallowed launch profiles. The successful resource-only and scanout guest logs enumerate VirtIO-GPU scanout 0 only. The scanout run retained its signed `scanout-v2` scope and existing preflight; no second VirtIO-GPU head was configured or commanded.
- `git diff --check`: run after implementation; no whitespace errors. Git reported only line-ending conversion notices for files with mixed historical line endings.

The first new EDID fixture run exposed the shared response-buffer overwrite and failed as expected. After snapshotting display-info before EDID reuse, the complete driver host suite passed. An initial Display Core script invocation under Windows PowerShell 5.1 failed because its existing common script references `$IsWindows`; rerunning under the repository's bundled PowerShell 7 succeeded. No test failure remains.

### Existing one-head BIOS/QEMU evidence from this run

The valid resource-only run is `build/verification/phase9g5e/resource-only/run-authorized-fc0cd64f38c14f4599e0d8b98b212375/`. The valid scanout run is `build/verification/phase9g5e/scanout/run-authorized-879a664fb88446199517fd4789f2ee50/`. Its `launch.json` uses the pinned `bios-pc-q35-9.2-tcg-rdrand-v2` profile and has no `max_outputs=2` override; the pinned QEMU default is one scanout. The guest log records only `scanout 0`. The QMP pre/post captures and `scanout-evidence.json` confirm the already-authorized one-head virtual-surface experiment and unchanged Standard VGA pixels. These are Phase 9G.5E regressions, not two-output validation.

## Limitations and failures

- Host test doubles do not establish device behavior on QEMU. The two-output driver path has not been exercised against an actual two-scanout QEMU device.
- The existing Phase 9G.5E `resources-v2` and `scanout-v2` authorization scopes identify operation classes but do not bind `output_count=2`, scanout IDs, or per-head geometry. They cannot authorize multi-output resource or scanout commands by implication.
- The successful QEMU regression run covered exactly the existing single-head Phase 9G.5E scopes and its default one-head VirtIO-GPU configuration. It was not interpreted as approval for two heads.
- The current single-device-reset design disconnects all outputs. Reconnection/recovery, hotplug, mirrored layouts, mixed-refresh scheduling, and compositor integration remain outside 9G.6A.

## Exact grant and preflight required for future two-output QEMU validation

Before any two-output resource or scanout command, the test protocol must provide a separately signed, same-run grant. A concrete bounded request should bind:

1. The exact pinned QEMU, BIOS, production ISO/kernel, machine, TCG/CPU profile, `max_outputs=2` device argument, VirtIO-GPU BDF `00:03.0`, fresh guest challenge, and unique run ID.
2. Exactly two enabled heads, scanout IDs 0 and 1, with their exact preflight-observed dimensions and XRGB8888 modes. The existing 9G.5E test footprint is one 64×64 resource per output (16,384 bytes and four 4 KiB backing pages each), with an explicit per-output and aggregate cap.
3. Only `RESOURCE_CREATE_2D`, `RESOURCE_ATTACH_BACKING`, bounded full-resource `TRANSFER_TO_HOST_2D` and `RESOURCE_FLUSH`, `SET_SCANOUT` selection/clear for scanout 0 and 1 with only their corresponding resources, then `RESOURCE_DETACH_BACKING` and `RESOURCE_UNREF` cleanup. No third head/resource, other GPU command class, mirroring, hotplug, or recovery path.
4. Host-verifier approval before any mutating resource or scanout operation, with same-run QMP/trace/serial evidence proving the pinned profile, expected device topology, exactly two enabled heads, and no pre-approval resource/scanout command.

The host preflight must verify the explicit two-head QEMU configuration and exact PCI topology, read the two-head `GET_DISPLAY_INFO`/EDID results, confirm that only scanouts 0 and 1 are enabled with the claimed dimensions, and capture their QMP surfaces plus the unchanged Standard VGA surface before authorizing resource/scanout operations. The trace must show no resource or scanout mutation before the preflight token. The signed claims must bind these same-run observations and the exact per-output limits.

The current authorization schema has no output-count/head-set claim; it must be extended or replaced with an equivalent exact-scope signed authorization before the runner can accept such a grant. This report is not that grant. No two-output QEMU preflight or device command was attempted.

**Recommended next action:** keep the two-output QEMU path blocked. Prepare and review the exact signed-claim/schema and host-preflight change, then obtain separate explicit approval before running that path. Do not advance to Phase 9G.6B until that validation is separately approved and completed.

## 2026-10-24 — signed two-output authorization preparation

This additive follow-up records the v3 authorization preparation. It supersedes the earlier schema limitation above; it does not replace the 2026-10-23 checkpoint evidence. The old report and all other uncommitted reports were preserved.

### Implementation

- Added signed protocol v3 while preserving the v1/v2 424-byte frame formats. The v3 manifest is 445 bytes and the signed frame is 509 bytes, below the 512-byte transport ceiling. The host and guest both verify Ed25519 signatures with the production pinned public key; the production private key remains outside the repository.
- Operation 4 authorizes read-only two-output discovery. Operation 5 is the separate bounded mutation grant. Both bind the pinned profile and QEMU/BIOS/Standard VGA ROM identities, production ISO SHA-256, run ID, guest challenge, observed PCI claims including VirtIO-GPU BDF `0000:00:03.0`, and evidence digest. Operation 5 additionally binds scanout IDs 0 and 1, exact observed rectangles and EDID state, the XRGB8888 resource format, and per-output and aggregate caps.
- The guest consumes one grant attempt per stage, checks the run/challenge/profile/device/framebuffer and fixed scope before accepting it, checks the stage freshness window again at mutation time, and defaults unknown GPU commands to deny. The v3 command gate allows only the seven signed command classes; it caps each resource at 64×64 XRGB8888, one resource/16,384 bytes/four pages per output and two resources/32,768 bytes/eight pages total. Transfers and flushes are separately capped. Only one selection attempt is allowed per output; bounded clear, detach, and unref retries remain available for cleanup. The transfer must succeed before selection; flush remains permitted after selection to retain the established transfer → select → flush order. The guest stops at `TWO_OUTPUT_ARMED`; this preparation does not execute any resource or scanout command.
- Added a read-only host preflight verifier and runner evidence collection for exactly two enabled guest heads, scanouts 0/1, exact mode geometry, PCI identities/BDFs/BAR topology before and after capture, per-head QMP screenshots, and unchanged Standard VGA pixels. The completed bundle verifier recomputes the preflight, stage-2 claims/evidence and signature, verifies the stage marker order and exact read-only GPU command allowlist, and rejects mutation traces.

The current production ISO built for the preserved regression run has SHA-256 `2d1f83d9e969f442c66f18185b16db36d78423b6b4088271b20927bb3071f041`; the build marker SHA-256 is `76e99768275188723718fb822d097a3c6116057e10a5220e0b647c09a636ac18`. These identify the artifacts used by the regressions below; a later rebuild requires re-verification and a new signed evidence digest.

### Exact proposed mutation-grant claims

The following is the exact v3 operation-5 scope and fixed profile identity proposed for the first experiment. It is a claim template, not a signed frame: the fresh run ID, RDRAND challenge, stage-1 evidence digest, QMP-preflight evidence digest, and mode rectangles must come from the same future read-only two-head run. No such run was launched here, so no real authorization frame was issued.

```json
{
  "protocol_version": 3,
  "operation": 5,
  "verifier_result": 1,
  "run_id": "<fresh 16-byte run ID, lowercase hex>",
  "challenge": "<fresh 32-byte guest RDRAND challenge, lowercase hex>",
  "profile_sha256": "52f43032273de09d143201b1e2bd2e562aee8367863f6784821cafe26211c824",
  "qemu_sha256": "b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7",
  "bios_sha256": "ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650",
  "vga_rom_sha256": "e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472",
  "iso_sha256": "2d1f83d9e969f442c66f18185b16db36d78423b6b4088271b20927bb3071f041",
  "evidence_sha256": "<SHA-256 of canonical same-run stage-2 preflight evidence>",
  "gpu": {
    "segment": 0, "bus": 0, "device": 3, "function": 0,
    "vendor_id": 6900, "device_id": 4176,
    "class_code": 3, "subclass": 128, "prog_if": 0, "command": 259,
    "bar1_base": 4273934336, "bar1_size": 4096,
    "bar4_base": 4261412864, "bar4_size": 16384
  },
  "vga": {
    "segment": 0, "bus": 0, "device": 2, "function": 0,
    "vendor_id": 4660, "device_id": 4369,
    "class_code": 3, "subclass": 0, "prog_if": 0, "command": 259,
    "bar0_base": 4244635648, "bar0_size": 16777216
  },
  "framebuffer": {
    "physical": 4244635648, "bytes": 4096000,
    "width": 1280, "height": 800, "pitch": 5120,
    "bpp": 32, "selected_index": 0, "framebuffer_count": 1, "mapping_stable": 1
  },
  "two_output": {
    "max_age_ms": 30000,
    "max_outputs": 2,
    "output_count": 2,
    "scanout_ids": [0, 1],
    "modes": [
      {"x": "<observed scanout 0 x>", "y": "<observed scanout 0 y>", "width": "<observed scanout 0 width>", "height": "<observed scanout 0 height>"},
      {"x": "<observed scanout 1 x>", "y": "<observed scanout 1 y>", "width": "<observed scanout 1 width>", "height": "<observed scanout 1 height>"}
    ],
    "edid_valid_mask": 3,
    "resource_format": 2,
    "per_output_max_resources": [1, 1],
    "per_output_max_bytes": [16384, 16384],
    "per_output_max_pages": [4, 4],
    "aggregate_max_resources": 2,
    "aggregate_max_bytes": 32768,
    "aggregate_max_pages": 8,
    "command_mask": 127
  },
  "wire": {
    "manifest_bytes": 445,
    "frame_bytes": 509,
    "signature": "<Ed25519 signature over the canonical 445-byte manifest>"
  }
}
```

`wire` is an explanatory wrapper and is not serialized as a claim. The actual protocol uses a 445-byte manifest followed by a 64-byte signature; the header records a 509-byte frame. The mode placeholders above must become observed 32-bit integers before signing.

The signed base claims also include the observed GPU/VGA vendor and device IDs, command registers and BAR extents, plus the Limine framebuffer identity. For the pinned profile the expected GPU is vendor/device `0x1af4:0x1050`, BAR1 `0xfebf1000/0x1000`, BAR4 `0xfe000000/0x4000`; Standard VGA is `0x1234:0x1111`, BAR0 `0xfd000000/0x01000000`. The guest and host bind the actual observed values into the manifest rather than substituting these expectations for live observations.

### Verification completed on 2026-10-24

- `tests/BuildVirtioGpuAuthHost.ps1`: passed; built host signer/verifier DLLs.
- Python compilation of the v3 protocol, stage-2 runner, and authorization/preflight tests: passed.
- `tests/phase9g6a_auth_test.py`: passed 29 negative cases covering forged/untrusted-key, replay, mismatched run/challenge/profile/QEMU/firmware/BDF/artifact/evidence/modes, expiry, oversized values, and incorrect scopes. Legacy v1 initialization and v2 single-output resource/scanout grants remained accepted.
- `tests/phase9g6a_preflight_test.py`: passed 17 preflight negatives, 4 stage-2 signer negatives, and 2 completion-verifier guard cases.
- `tests/phase9g5d_auth_test.py`: passed 19 grant negatives and 9 unsupported-profile negatives.
- `tests/VirtioGpuDriverHost.ps1`: passed, including the new production command-gate host test for transfer-before-selection, post-selection flush, one selection per output, and bounded clear retries.
- `tests/DisplayHost.ps1`: passed.
- `tests/Phase9G5E.ps1 -Python <bundled Python> -TimeoutSeconds 120`: exit 0. It rebuilt the production kernel and canonical `build/seyrix.iso`, then passed the preserved 9G.5D and 9G.5E BIOS/QEMU single-output cases. The authorized resource-only run is `build/verification/phase9g5e/resource-only/run-authorized-ee8c99b5f3e74fd28c8701165c98ff9b/`; the authorized scanout run is `build/verification/phase9g5e/scanout/run-authorized-e8afab1b504142f7bf2d55bff89f1695/`. These are single-output regressions, not evidence for two-output behavior.
- `git diff --check`: passed. QEMU invocations in this verification were only the existing authorized 9G.5D/9G.5E scenarios. No two-output QEMU run, resource/scanout command, physical GPU initialization, physical disk write, or GitHub push occurred.

### Independent security review and decision

The independent reviewer found no v3 grant bypass: signature, one-shot replay, scope, size, freshness, command, resource, and cleanup checks fail closed; stage 2 binds recomputed preflight and stage-1 evidence; the guest rechecks mode/device state after acceptance; and final bundle verification checks marker order and the complete read-only GPU command allowlist. The review recommends **GO for read-only two-head QEMU preparation** and **NO-GO for the first resource/scanout mutation experiment** until its dedicated bounded execution sequence is implemented and reviewed. No two-output mutation sequence was run or validated here. Phase 9G.6B has not started and remains not approved.

## 2026-10-24 — bounded two-output execution host verification

This checkpoint resumes the existing uncommitted Phase 9G.6A work. It preserves the earlier report sections and artifacts. The implementation now includes the bounded operation-5 execution path, but this host verification does not authorize or run that QEMU path.

### Execution barrier and cleanup

- The guest emits `SEYRIX_GPU_TWO_OUTPUT_ARMED` with zero resource and scanout commands, then waits for a signed START frame and a separate signed COMMIT frame before allocating test backing pages or issuing a mutating VirtIO-GPU command.
- START and COMMIT use distinct domain-separated Ed25519 frames. Each signature binds its phase magic, the exact 16-byte run ID, the 32-byte guest challenge, and the operation-5 evidence digest. The guest verifies each against the pinned production public key and rechecks grant freshness after both acknowledgments. Missing, stale, forged, phase-swapped, run/challenge/evidence-mismatched, or duplicate START-as-COMMIT acknowledgments fail before allocation.
- The host runner signs START only after `_verify_two_output_start_barrier` confirms the same-run read-only command trace, exact ARMED and stage-2 markers, no PCI writes or mapping changes, and matching running QMP snapshots with unchanged PCI topology/BAR mappings. It waits for the guest's exact START_ACCEPTED marker before signing and sending COMMIT, then waits for COMMIT_ACCEPTED before accepting presentation evidence.
- After COMMIT verification, the guest requires a bounded 100 ms quiet serial-input interval, checks timer/deadline arithmetic for overflow, and polls once after the final yield. Any queued byte blocks mutation. The host runner owns the exclusive serial connection and sends no more bytes after COMMIT until cleanup is requested. A finite quiet interval cannot detect arbitrary input arriving after the final poll; this trusted-runner ordering is a residual assumption.
- Execution remains limited to scanouts 0 and 1 and one 64×64 XRGB8888 resource per output, with four backing pages per resource. The serialized sequence is create, attach, transfer, select, flush, clear, detach, and unref for each correctly attributed output. Existing per-output quotas, generations, ownership checks, shared-queue serialization, and device-wide reset behavior remain in force.
- Failures enter bounded cleanup. The driver clears every possibly selected scanout before detaching backing, releases host resources only after device ownership is safe, and resets the shared device after an incomplete or uncertain cleanup. If reset cannot establish quiescence, queue/DMA memory remains quarantined. The offline completion verifier checks both virtual surfaces and unchanged Standard VGA pixels.

### Verification completed on 2026-10-24

- `tests/BuildVirtioGpuAuthHost.ps1`: **exit 0**; built host-only Ed25519 signer/verifier fixtures. The production private key remains outside the repository.
- Python compilation of the protocol, runner, authorization, preflight, execution-verifier, and driver-host modules: **exit 0**.
- `tests/phase9g5d_auth_test.py`: **passed**; 19 grant-negative cases and 9 rejected launch-profile cases. Existing v1/v2 behavior remains covered.
- `tests/phase9g6a_auth_test.py`: **passed**; 29 v3 negative cases for forged, replayed, mismatched, expired, oversized, and incorrectly scoped grants, plus legacy 9G.5E compatibility and the 512-byte frame bound.
- `tests/phase9g6a_preflight_test.py`: **passed**; 17 preflight negatives, 4 stage-2 signer negatives, and 2 completion-verifier guards.
- `tests/phase9g6a_execution_verifier_test.py`: **passed**; 7 trace/marker cases, 27 START-barrier and marker cases, 12 signed-ack cases, and 3 dual-surface screenshot cases.
- `tests/VirtioGpuDriverHost.ps1`: **exit 0**. The host matrix injected failure at all 16 per-output command boundaries, six malformed completion forms, timeout/reset quarantine, partial cleanup, and device-wide reset. It also checked stale/missing/forged/mismatched/duplicate acknowledgments, per-output attribution, exact resource bounds, DMA ownership, and shared-queue serialization. The production quiet-input helper fixtures cover empty input, an in-window extra byte, and an extra byte arriving during the final yield at the deadline.
- `tests/DisplayHost.ps1`: **exit 0**; ABI compatibility, quotas, lifecycle, events, teardown, and PMM recovery passed.
- `tests/Phase9G5E.ps1 -Python <bundled Python> -TimeoutSeconds 120`: **exit 0**. It rebuilt the production kernel and canonical `build/seyrix.iso`, then passed existing authorized 9G.5D/9G.5E single-output BIOS/QEMU regressions: default-off and authorization-timeout cases, forged-signature rejection, GPU-absent, invalid resource and scanout authorization, authorized resource-only, and authorized scanout. The successful resource-only and scanout bundles were `build/verification/phase9g5e/resource-only/run-authorized-039d128392144da383b7fdf4480cfe7f/` and `build/verification/phase9g5e/scanout/run-authorized-04615b7d6cb5445abe72bd4e062f0af1/`; those remain one-head regressions.
- Current production ISO SHA-256: `947c5a40b27e29100683251bcf49a9fdab17d6ea0d5665a10fcc9e82f30dcdae`. Build-marker SHA-256 after the final rebuild: `7e5d8ac1f0130a77e0c08152d814fcb1a64da0a8790846fe42daac6a67d3a658`.
- `git diff --check`: **passed**. Git printed line-ending conversion notices for existing mixed-line-ending files.

An intermediate host compile caught a test-fixture linkage mistake while adding the deadline-boundary input case. The fixture was changed to use explicit harness scheduling hooks, and the complete driver host suite then passed. No unresolved test failure remains.

### Independent security review

The independent reviewer found and prompted correction of the COMMIT drain boundary: input arriving during the final `thread_yield` could previously escape the quiet-window check. The shared drain helper now performs the final UART poll and the host suite tests that exact tick boundary. The reviewer then found no further blocker in START/COMMIT ordering, same-run binding, trace/QMP gate, command scope, or cleanup/reset behavior.

The remaining security limitation is that no finite quiet interval can rule out a byte arriving after its last poll. Readiness therefore depends on the exclusive trusted runner sending one COMMIT and no further input until cleanup is requested; the runner follows that order. The duplicate-frame end-to-end case is represented by a host-only synthetic fault flag, with the production drain helper tested separately. No serial or two-output QEMU execution was performed.

### Decision

| Decision area | Result | Boundary |
|---|---|---|
| Host-side two-output execution readiness | **GO** | Production build, host fault matrix, authorization/preflight/completion tests, and existing regressions passed; independent security review found no remaining blocker within the trusted-runner model. |
| First two-output QEMU resource/scanout mutation | **NO-GO pending separate approval** | No two-output QEMU run or operation-5 grant was issued. A fresh run-specific read-only preflight, exact observed modes and evidence digest, signed same-run operation-5 grant, START/COMMIT barrier, and separate user approval remain required. |
| Phase 9G.6B | **Not started / not approved** | This checkpoint verifies only 9G.6A host-side execution readiness. |

No physical GPU initialization, physical disk write, PCI passthrough, GitHub push, or Phase 9G.6B work occurred. The QEMU cases above were only the already-authorized single-output 9G.5D/9G.5E regressions.

### Exact authorization request prepared for the first QEMU experiment

The following is the proposed authorization request, not a signed grant. The fixed artifact/profile/device limits below are exact. The run ID, guest challenge, canonical stage-2 evidence digest, and mode rectangles cannot be filled until a separately approved read-only two-head preflight observes them in the same run. No request was signed or issued here.

Request one operation-5 v3 grant for exactly one run on the pinned `bios-pc-q35-9.2-tcg-rdrand-v2` BIOS/TCG profile and the production artifact identified by ISO SHA-256 `947c5a40b27e29100683251bcf49a9fdab17d6ea0d5665a10fcc9e82f30dcdae` and final-build marker SHA-256 `7e5d8ac1f0130a77e0c08152d814fcb1a64da0a8790846fe42daac6a67d3a658`. Require the same-run guest challenge, exact stage-2 preflight evidence digest, pinned QEMU/BIOS/VGA-ROM identities, VirtIO-GPU BDF `0000:00:03.0`, Standard VGA BDF `0000:00:02.0`, and live PCI/BAR/framebuffer claims. QMP must show exactly two enabled VirtIO-GPU heads at scanouts 0 and 1, with the observed rectangle for each head, unchanged device topology/BAR mappings, and unchanged Standard VGA pixels before mutation.

Authorize only the following operation-5 claim scope:

The angle-bracketed values below are intentionally non-signable placeholders. Before signing, replace the run ID, challenge, and evidence digest with fresh same-run values and replace each mode placeholder with the observed unsigned integer from the read-only preflight.

```json
{
  "protocol_version": 3,
  "operation": 5,
  "verifier_result": 1,
  "run_id": "<fresh 16-byte run ID, lowercase hex>",
  "challenge": "<fresh 32-byte guest RDRAND challenge, lowercase hex>",
  "profile_sha256": "52f43032273de09d143201b1e2bd2e562aee8367863f6784821cafe26211c824",
  "qemu_sha256": "b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7",
  "bios_sha256": "ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650",
  "vga_rom_sha256": "e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472",
  "iso_sha256": "947c5a40b27e29100683251bcf49a9fdab17d6ea0d5665a10fcc9e82f30dcdae",
  "evidence_sha256": "<canonical same-run stage-2 read-only preflight evidence SHA-256>",
  "gpu": {
    "segment": 0, "bus": 0, "device": 3, "function": 0,
    "vendor_id": 6900, "device_id": 4176,
    "class_code": 3, "subclass": 128, "prog_if": 0, "command": 259,
    "bar1_base": 4273934336, "bar1_size": 4096,
    "bar4_base": 4261412864, "bar4_size": 16384
  },
  "vga": {
    "segment": 0, "bus": 0, "device": 2, "function": 0,
    "vendor_id": 4660, "device_id": 4369,
    "class_code": 3, "subclass": 0, "prog_if": 0, "command": 259,
    "bar0_base": 4244635648, "bar0_size": 16777216
  },
  "framebuffer": {
    "physical": 4244635648, "bytes": 4096000,
    "width": 1280, "height": 800, "pitch": 5120,
    "bpp": 32, "selected_index": 0, "framebuffer_count": 1,
    "mapping_stable": 1
  },
  "two_output": {
    "max_age_ms": 30000,
    "max_outputs": 2,
    "output_count": 2,
    "scanout_ids": [0, 1],
    "modes": [
      {"x": "<observed scanout 0 x>", "y": "<observed scanout 0 y>", "width": "<observed scanout 0 width>", "height": "<observed scanout 0 height>"},
      {"x": "<observed scanout 1 x>", "y": "<observed scanout 1 y>", "width": "<observed scanout 1 width>", "height": "<observed scanout 1 height>"}
    ],
    "edid_valid_mask": 3,
    "resource_format": 2,
    "per_output_max_resources": [1, 1],
    "per_output_max_bytes": [16384, 16384],
    "per_output_max_pages": [4, 4],
    "aggregate_max_resources": 2,
    "aggregate_max_bytes": 32768,
    "aggregate_max_pages": 8,
    "command_mask": 127
  }
}
```

The command mask permits only bounded resource create, backing attach, full-resource transfer, flush, scanout select/clear, backing detach, and unref/cleanup. The runner must send signed START only after the read-only trace and QMP topology checks pass, then signed COMMIT only after the guest accepts START. Verify both virtual surfaces and unchanged Standard VGA pixels, and require cleanup completion with no remaining resources or backing pages. Any mode, topology, trace, signature, freshness, cleanup, or evidence mismatch means abort and fail closed. This request is prepared for separate approval; it was not executed.

## 2026-10-24 — first authorized two-output QEMU run (preflight failed)

### Verdict

**FAIL — the read-only discovery stage did not establish two enabled heads.** The one authorized QEMU invocation stopped after the guest accepted the operation-4 discovery grant and failed during transport/output initialization. No operation-5 grant, START, or COMMIT was issued, and no resource or scanout mutation command occurred. The two-output QEMU behavior therefore remains unverified. No retry was made.

### Exact run and environment

The existing runner was invoked once with `--scenario authorized --scope two-output-v3`; the production ISO hash was checked immediately before launch. The temporary `SEYRIX_GPU_AUTH_KEY` environment value pointed to the existing host-only signing seed outside the repository and was removed after the run. The seed contents were not printed or included in the report.

```powershell
& 'C:\Users\quake\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe' `
  'tests/phase9g5d_ownership.py' run `
  --qemu 'C:\Program Files\qemu\qemu-system-x86_64.exe' `
  --share 'C:\Program Files\qemu\share' `
  --iso 'C:\Users\quake\Desktop\Coding\Seyrix\build\seyrix.iso' `
  --build-marker 'C:\Users\quake\Desktop\Coding\Seyrix\build\virtio-gpu-production-build.json' `
  --kernel-map 'C:\Users\quake\Desktop\Coding\Seyrix\build\kernel.map' `
  --output-root 'C:\Users\quake\Desktop\Coding\Seyrix\build\verification\phase9g6a' `
  --timeout 120 --scenario authorized --scope two-output-v3
```

The runner launched QEMU 11.0.50 (`v11.0.0-12631-g54e84cdc7a`) on `pc-q35-9.2`, single-threaded TCG, `qemu64,+rdrand`, 512 MiB, one vCPU, BIOS boot, and no host GPU acceleration or passthrough. It disabled automatic devices, used the production ISO as CD-ROM, placed Standard VGA at `0000:00:02.0`, and configured VirtIO-GPU at `0000:00:03.0` with `max_outputs=2`. No physical device or disk was accessed.

| Input | Observed SHA-256 | Expected | Result |
|---|---|---|---|
| QEMU executable | `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7` | Same | Match |
| SeaBIOS | `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650` | Same | Match |
| Standard VGA ROM | `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472` | Same | Match |
| Production ISO | `947c5a40b27e29100683251bcf49a9fdab17d6ea0d5665a10fcc9e82f30dcdae` | Same | Match |
| Production build marker | `7e5d8ac1f0130a77e0c08152d814fcb1a64da0a8790846fe42daac6a67d3a658` | Reported final marker | Match |

### Authorization and preflight evidence

- Run ID: `d58ac8e337354761b92914d99046b578`.
- Guest RDRAND challenge: `a397cad84f6767a93fdd76de61392d9a18c668ff7da27d0fdd04eac44994fb95`.
- The host pre-grant ownership verifier returned `PASS_EVIDENCE_ONLY`; canonical operation-4 evidence SHA-256 was `0831885f32fa7266c2cbf05146bac5a8a00c70e69d94b57011b5eb1f0040d096`.
- The legitimate production signer issued a 509-byte v3 operation-4 discovery frame (SHA-256 `860340d8f45ca1448cae47199bb4d3abc881b759d8f470f7197f0b3cb3b98774`). The guest logged `SEYRIX_GPU_GATE_PERMIT_ACCEPTED` for `virtio-gpu-two-output-discovery` with the matching run, challenge, and evidence digest.
- The guest and QMP pre-grant evidence identified VirtIO-GPU `1af4:1050` at `0000:00:03.0` (BAR1 `0xfebf1000/0x1000`, BAR4 `0xfe000000/0x4000`) and Standard VGA `1234:1111` at `0000:00:02.0` (BAR0 `0xfd000000/0x01000000`).
- The pre-grant QMP gate snapshot showed the expected devices with the VirtIO-GPU not started, status zero, empty features, and zeroed queue rings. No QMP snapshot was captured after operation-4 transport startup or after failure, so post-startup topology/BAR stability was not established.
- After operation-4 acceptance, the guest logged only scanout 0 at 1280×800, then emitted `SEYRIX_GPU_GATE_BLOCKED reason=preinit-recheck-or-transport-initialization`. The trace contains one `GET_DISPLAY_INFO` and one `GET_EDID` request for scanout 0; the guest logs that head only after its EDID validity check. There is no scanout-1 EDID request. The saved trace does not include the display-info response payload, so it cannot distinguish a disabled second head from invalid second-head geometry.
- The host did not reach `SEYRIX_GPU_OUTPUTS_READY` or `SEYRIX_GPU_STAGE2_WAIT`. Therefore it did not compute the canonical stage-2 digest, issue an operation-5 grant, or collect two-head QMP/screenshot preflight evidence. The bundle contains no stage-2 grant, START/COMMIT tokens, or stage-2 captures.
- The command trace contains no `RESOURCE_CREATE_2D`, `RESOURCE_ATTACH_BACKING`, `TRANSFER_TO_HOST_2D`, `SET_SCANOUT`, `RESOURCE_FLUSH`, `RESOURCE_DETACH_BACKING`, or `RESOURCE_UNREF`. No resource or backing page was allocated. Operation-4 startup did produce PCI BAR-probe/config writes, VirtIO status/queue setup, and reset activity; these are visible in the trace and are not operation-5 resource or scanout commands. Standard VGA pixels were not captured for comparison.
- Standard VGA pixel integrity was not compared because the stage-2 preflight did not run. No post-failure QMP snapshot or presentation screenshot was saved. The guest did not reach the operation-5 cleanup handshake; with no resource created or backing attached, the runner stopped QEMU through its failure teardown.

### Runner correction and independent review

Before the run, the runner was narrowly corrected to attempt the Standard VGA, VirtIO head 0, and VirtIO head 1 presentation captures independently before returning to the cleanup handshake. If all captures succeed, pattern and VGA verification runs before cleanup. A focused regression injected a head-0 screenshot failure and confirmed that head 1 is still attempted; it also confirmed verification follows all successful captures. `tests/phase9g6a_execution_verifier_test.py` passed. The independent reviewer approved the change and separately inspected this run's bundle: the requested launch identities and preauthorization evidence hashes matched, the guest failed at operation-4 output initialization, and no operation-5 grant or resource/scanout mutation occurred.

### Evidence bundle and limitations

The preserved partial bundle is `build/verification/phase9g6a/run-authorized-d58ac8e337354761b92914d99046b578/`. It contains the launch records, initial and pre-grant QMP snapshots, preauthorization ownership proof, guest serial, QEMU trace, and their evidence hashes; `qemu.log` is empty. The operation-4 evidence and QEMU trace SHA-256 values are `0831885f32fa7266c2cbf05146bac5a8a00c70e69d94b57011b5eb1f0040d096` and `425e6cb2a7d429195a4d095b8594e0a0f1a9d6d4c5ebb3954570b92efd95bfcb`. The independent reviewer recomputed the saved preauthorization evidence hashes and confirmed the failure point, absence of operation-5 authorization/mutations, and missing post-failure QMP/screenshot evidence. This is an incomplete preflight bundle, not a completed experiment bundle. Phase 9G.6B remains unstarted and unapproved. Any further QEMU attempt requires new explicit authorization.
