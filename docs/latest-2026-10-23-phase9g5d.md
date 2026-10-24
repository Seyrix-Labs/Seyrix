# Seyrix Phase 9G.5E — Controlled VirtIO-GPU 2D Resource and Presentation Validation

**Date:** 2026-10-23  
**Result:** The pinned BIOS/QEMU TCG resource-only and separately authorized scanout experiments passed. **GO for the bounded 2D resource lifecycle and separate VirtIO-GPU virtual output in this profile only.** There is no physical-monitor or VBlank evidence. **NO-GO for Phase 9G.6; it was not started.**

## Phase 9G.5E decisions

| Decision | Result | Limit |
|---|---|---|
| Resource operations | **GO** | 64×64 XRGB8888 resource, four pinned 4 KiB pages, bounded transfer/flush rectangles, one resource lifecycle, and host fault tests in the pinned BIOS/QEMU TCG and host-test profiles. |
| Scanout presentation | **GO for the controlled QEMU experiment** | Separate `seyrix-virtio-gpu` virtual output was selected only after resource validation and host QMP preflight. The Standard VGA capture stayed pixel-identical. No physical display or VBlank was tested. |
| Next phase | **NO-GO / not begun** | Phase 9G.6 remains outside this work. No Aero migration, physical GPU, physical disk, PCI passthrough, or UEFI testing occurred. |

## Authorization and implementation

The existing version-1 authorization remains limited to `virtio-gpu-2d-init`. Protocol version 2 adds distinct signed operation values and explicit QEMU `fw_cfg` selectors: `resources-v2` authorizes 2D resource operations; `scanout-v2` authorizes resource operations plus the separately gated scanout experiment. A v1 initialization grant cannot authorize resource commands or any `SET_SCANOUT`, including `SET_SCANOUT(0)` cleanup.

The command submission boundary checks the accepted version and operation. Production scanout also requires that the scoped test is active, the resource-only checks have completed, the host has captured both QMP outputs, and the run/challenge-bound preflight token has arrived. Only the test resource ID can be selected or cleared. Generic Display Core prepare/submit calls are disarmed before publishing or connecting the v2 output and stay disarmed for the rest of that boot. The grant is revoked after the experiment; the transport remains active-idle for QMP capture. The host preflight token is a software handshake over the trusted local test harness; correctness depends on the host issuing it only after the independent QMP checks. The Display Core ABI, Aero, compositor, shell, and Standard VGA path were not changed by this phase.

## Resource-only validation

The `resources-v2` BIOS run created resource ID 1 at 64×64 XRGB8888 (16,384 bytes), attached exactly four page-aligned 4 KiB backing entries, pinned them for device ownership, and checked the byte size, stride, dimensions, page count, and identity-mapped physical ranges before publication. It wrote a four-color quadrant pattern, issued four 32×32 `TRANSFER_TO_HOST_2D`/`RESOURCE_FLUSH` pairs and a bounded 64×64 transfer/flush, then detached backing, completed the fence, unpinned and freed pages, and unreferenced the host resource.

The QEMU trace contains CREATE, ATTACH, all transfers/flushes, DETACH, and UNREF; it contains **zero `SET_SCANOUT` commands**. The guest reports `RESOURCE_ONLY_PASS`, `scanout_commands=0`, and no configured presentation. These flushes demonstrate protocol and completion behavior only; no display update is inferred from them.

Evidence bundle: `build/verification/phase9g5e/resource-only/run-authorized-20c58e3472a748dab1422244ca0715e1/`. It contains the signed claims and frame, guest serial, QEMU command trace, launch profile, live/final QMP snapshots, and independently recomputed post-authorization evidence.

## Scanout and output-isolation evidence

Only after the resource-only run passed, the `scanout-v2` BIOS run repeated that resource lifecycle and paused before `SET_SCANOUT`. The host captured QMP device state and device-targeted screenshots, confirmed separate qdev targets and unchanged PCI mappings, then sent the explicit preflight token. The guest issued one `SET_SCANOUT` for the test resource, flushed it, waited for host capture, issued `SET_SCANOUT(0)`, detached and destroyed the resource, and revoked authorization.

QMP identifies `seyrix-standard-vga` at `00:02.0` and `seyrix-virtio-gpu` at `00:03.0`. The Standard VGA output was 1280×800 before and after; both decoded pixel arrays have SHA-256 `da8c959d3239d95e91e60f4fb8ca3ae17a17df3bd65504670b5a7d5750c3d680`. The VirtIO-GPU target was black at 640×480 before selection and 64×64 after selection; its post-capture quadrants were red, green, blue, and white. QMP’s control-queue used index advanced from 14 before scanout to 16 after selection and clear. The trace verifier confirms there was no `SET_SCANOUT` before preflight, exactly one selection before capture, and a later clear.

Evidence bundle: `build/verification/phase9g5e/scanout/run-authorized-39b51e5a5bbe4d3dbcbead870ddc9ba9/`. The four PNGs, pre/present QMP snapshots, trace prefixes and hashes, guest log, and `scanout-evidence.json` are retained there. The screenshots are QEMU virtual-surface evidence; physical monitor output and VBlank are explicitly unverified. QMP `screendump` defaults to PPM, so the runner requests PNG explicitly, supported since QEMU 7.1; see the [QMP screendump reference](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html).

## Fault injection and limits

Host-side tests compile and exercise the production VirtIO-GPU driver code. They passed for host `OUT_OF_MEMORY` on resource creation; `ERR_INVALID_RESOURCE_ID` on transfer; malformed response type, short used length, missing fence flag, bad fence, wrong used descriptor ID, duplicate completion, and used-index corruption; an unaligned DMA page rejected before publication; transport allocation rollback/fragmentation; reset timeout and late completion quarantine; and 16 repeated create/attach/transfer/scanout/flush/detach/unref lifecycles. The invalid-resource response test checks uncertain ownership and DMA quarantine after backing exposure. The DMA fault case checks early rejection and safe rollback. Existing Display Core held-late, bad-fence, bad-used-ID, duplicate-completion, and process-exit cases also passed.

These fault tests use a host device model; they do not claim QEMU fault injection. The DMA fault matrix does not include every possible invalid/out-of-range physical address or partial pin failure, and faults were not injected separately at every 2D command. Resource exhaustion was tested with a host OOM response, not by filling every resource-table slot. The timeout/late-completion injection exercises the attach path; completion/quarantine behavior for every possible command-specific timeout remains unverified. The 5D suite tests authorization timeout for v1; v2 scopes were exercised with forged-signature rejection, not a separate v2 timeout run. QEMU's transfer trace does not include transfer rectangle fields, so transfer bounds are established by guest validation and test construction; the host trace records the five transfers and exact bounded flush rectangles.

## BIOS/QEMU regressions and verification

`tests/Phase9G5E.ps1 -Python <bundled Python> -TimeoutSeconds 120` completed with exit 0. It ran the host fault suite, rebuilt the production kernel and canonical ISO, ran all preserved Phase 9G.5D cases, then GPU-absent BIOS/QEMU, forged-signature v2 resource and scanout grants, valid resource-only authorization, and finally valid scanout authorization. The existing 5D cases passed for default-off, authorization timeout, valid initialization-only grant, and forged signature. The production ISO includes BIOS and UEFI boot entries, but only the pinned BIOS/QEMU TCG profile was booted.

The 11 Phase 9G.5C deterministic ownership regressions passed. Authorization tests passed the RFC 8032 vector, v1/v2 valid scopes, 19 negative grant cases, and 9 disallowed QEMU profile cases. The exact BIOS test profile used QEMU 11.0.50, machine `pc-q35-9.2`, single-threaded TCG, and `qemu64,+rdrand`; no disk is attached.

Phase 9G.5E BIOS evidence locations:

- GPU absent: `build/verification/phase9g5e/gpu-absent/run-gpu-absent-87d6e7262d2f4903a92d292dbdb6cc51/`
- Invalid resource grant: `build/verification/phase9g5e/resource-invalid-authorization/run-forged-signature-a6ebbb259d934eadb02a312c31c7a3b3/`
- Invalid scanout grant: `build/verification/phase9g5e/scanout-invalid-authorization/run-forged-signature-ec55f2107d1d4fe781c6b036110d0198/`
- Valid resource-only: `build/verification/phase9g5e/resource-only/run-authorized-20c58e3472a748dab1422244ca0715e1/`
- Valid scanout: `build/verification/phase9g5e/scanout/run-authorized-39b51e5a5bbe4d3dbcbead870ddc9ba9/`
- Preserved 5D regressions: `build/verification/phase9g5d/` (the final suite run IDs are recorded in each bundle).

During integration, the first PNG preflight attempt failed closed before `SET_SCANOUT` because the runner had relied on QMP's default PPM format. The runner now explicitly requests PNG. A prior 5C verifier also assumed the pre-authentication build marker; it was made compatible with both the preserved historical marker and the current versioned authenticated marker. The forged scanout verifier was corrected to accept a valid rejection bundle without presentation files, and trace verification now checks the complete resource lifecycle and bounded flush sequence. Both pre-grant and completed bundle inventories reject symlinks and nested directories. The complete suite passed against the final driver and command-trace verifier. After the final pre-grant inventory hardening, the 11 ownership tests, 19 authorization negatives, 9 profile negatives, and final resource, scanout, and forged-scanout bundles were reverified.

**Recommendation:** resources and the separate headless VirtIO-GPU virtual output are GO only in the exact pinned BIOS/QEMU TCG profile and bounded test path. Do not infer physical display presentation, VBlank, general compositor presentation, or readiness for Phase 9G.6 from this evidence.

---

## Prior phase record: Phase 9G.5D (preserved)

### Outcome

The production guest now accepts one host authorization only after validating an Ed25519 signature over the exact run, a fresh guest challenge, pinned QEMU and firmware identities, PCI device and framebuffer ownership claims, a verified host result, and the single permitted operation `virtio-gpu-2d-init`. Missing, malformed, stale, wrong-key, wrong-scope, or forged input fails closed.

After acceptance, the guest checks live PCI identity, PCI Command, GPU BAR1 and BAR4 bases and extents, Standard VGA BAR0, framebuffer ownership, and the PCI capability layout. It repeats those checks before transport initialization and again immediately before changing the VirtIO device's PCI Command and setting up its queue. A valid grant reached VirtIO feature negotiation, queue setup, display-info, and EDID queries. The guest reported `status=ACTIVE`; QMP reported the VirtIO device started without vhost and the control queue had nonzero ring addresses.

No 2D resource was created, no guest buffer was submitted, and no scanout change or visual output test was performed in this phase. The GO decision is limited to the initialization path demonstrated above.

### Authorization protocol

- **Manifest:** fixed canonical big-endian v1 format: 360-byte signed body and 64-byte Ed25519 signature, exactly 424 bytes on the wire (512-byte parser ceiling). It contains the run ID, 32-byte guest challenge, profile/QEMU/BIOS/VGA-ROM/ISO/evidence SHA-256 values, GPU and VGA PCI identity/Command/BAR claims, framebuffer ownership, verifier result, and operation. The parser rejects any other length, version, reserved value, identity, claim, result, or operation.
- **Signature and guest key:** Ed25519 per [RFC 8032](https://www.rfc-editor.org/rfc/rfc8032), verified with vendored Monocypher 4.0.3 `crypto_ed25519_check`. The production public-key SHA-256 is `b531686fa23cafc1ffa4322d0d40199730efeecf4dc075e35878f75068381350`. The matching private seed is held outside the repository, guest, ISO, and firmware at `%LOCALAPPDATA%\Seyrix\keys\gpu-auth-ed25519.seed`; its observed ACL is limited to SYSTEM, Administrators, and the current user. The host loader also checks that the key path resolves outside the repository and that the seed is exactly 32 bytes. The guest contains no signing material.
- **Freshness:** the guest checks CPUID support and obtains four distinct, nonzero, non-all-ones 64-bit RDRAND values for the 32-byte challenge. It fails closed if RDRAND is unsupported or does not return successfully within 64 attempts per word. The host does not choose the challenge. QEMU seed and replay options are rejected by the exact launch allowlist. In this pinned TCG build, RDRAND is backed by QEMU's guest-random path and the host QCrypto random source ([QEMU TCG helper](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/target/i386/tcg/int_helper.c), [QEMU guest-random source](https://github.com/qemu/qemu/blob/54e84cdc7af22e1b6f3f309fea25404fac17beec/util/guest-random.c)); this is a host-software trust assumption, not an independent hardware entropy claim.
- **Host verifier and issue rule:** the verifier hashes and snapshots the same-run QMP, guest serial, QEMU stderr, launch, trace, build marker, kernel map, and ownership-proof inputs; it independently reconstructs the ownership verdict and enforces the closed QEMU argument profile. It loads the host-only seed and signs only after those checks and the fresh guest challenge match. The signer is trusted host code and is not an independent security boundary from processes allowed to read the key.
- **Transport:** the guest reads a bounded frame from COM1 over a loopback TCP connection. It reads the fixed header, bounds the declared length to 512 bytes, applies a 30-second deadline, and accepts only the exact 424-byte frame. No bytes are trusted before signature, schema, challenge, run, profile, firmware, device, framebuffer, verifier-result, and operation checks. The guest permits only one verification attempt per boot session. COM1 and QMP are local unauthenticated sockets; the signature prevents an unauthenticated party from minting a grant, while local interference can still disrupt or race a run.

The signed run ID and profile hashes prevent accidental cross-run/configuration reuse; the fresh RDRAND challenge rejects a copied grant even if a run identifier is reused. QEMU and firmware hashes bind the grant to the tested binaries. The guest independently checks its visible PCI and framebuffer claims; it relies on the signed verifier assertion for host-side QEMU, firmware, ISO, and evidence hashes.

### Trust boundary and remaining risk

The trust boundary includes the host OS, the pinned QEMU executable and its host RNG, the evidence-verifier process, the exact BIOS/VGA ROM/ISO inputs, and the host account and processes with signing-key access. The observed key ACL is an OS custody control; the signer itself does not enforce filesystem ACL policy. The production kernel's pinned public key is only meaningful when the expected kernel/ISO was launched; this BIOS test has no secure-boot root or hardware attestation.

The rechecks narrow but cannot eliminate TOCTOU: the host/QEMU PCI state can change after the last config-space read and before the PCI Command write or subsequent MMIO. QMP does not provide an atomic ownership lock, and the loopback QMP endpoint has no peer authentication. The host/verifier/QEMU process is trusted for this test profile. No post-grant QMP hot-unplug fault-injection run was performed; device-claim mismatch is covered by signed negative test vectors, and the live recheck path was exercised on the successful pinned run. Do not generalize this mechanism to an untrusted host or a physical GPU.

### Pinned profile and evidence

The complete run used QEMU 11.0.50, package `v11.0.0-12631-g54e84cdc7a`, with the pinned executable SHA-256 `b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7`; machine `pc-q35-9.2`; single-threaded TCG; `qemu64,+rdrand`; SeaBIOS SHA-256 `ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650`; and Standard VGA ROM SHA-256 `e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472`. The exact profile ID is `bios-pc-q35-9.2-tcg-rdrand-v2`. The QEMU launch disables automatic/default devices and host GPU acceleration and uses no disk or passthrough.

The guest and QMP agreed on VirtIO-GPU `1af4:1050`, `0000:00:03.0`, class `03:80:00`, and Standard VGA `1234:1111`, `0000:00:02.0`. Before initialization, the signed GPU Command was `0x0103` (I/O and memory decode enabled, bus mastering clear); the signed VGA Command was also `0x0103`. GPU BAR1 was `0xfebf1000`/4 KiB; GPU BAR4 was `0xfe000000`/16 KiB; VGA BAR0 was `0xfd000000`/16 MiB. The unique stable framebuffer was at `0xfd000000`, 1280×800×32, pitch 5120, 4,096,000 bytes.

The authorized trace shows the guest's permit record before post-permit GPU BAR sizing/mapping, PCI Command enable, VirtIO status transitions `1 → 3 → 11 → 15`, control-queue notifications, `GET_DISPLAY_INFO`, and `GET_EDID`. The exact pre-grant trace prefix was retained and checked. Timeout and forged-signature traces have no post-gate guest PCI config writes, ownership-device mapping changes, writes in either GPU BAR, queue notifications, GPU commands, or active status transitions. The verifier permits the pinned QEMU's final zero-status stop callback after the guest is stopped; it is not counted as guest initialization.

| Scenario | Run ID | Observed result | Evidence bundle |
|---|---|---|---|
| Default-off | `23fc0d9092cb430998befc28dee30cb7` | `PASS_DEFAULT_OFF`; guest reported disabled and continued normal boot | `build/verification/phase9g5d/run-default-off-23fc0d9092cb430998befc28dee30cb7/` |
| Authorization timeout | `794baa938abb4ab585245c85bce3d536` | `PASS_AUTHORIZATION_TIMEOUT_REJECTED`; no frame sent, guest rejected the missing/short input and continued normal boot | `build/verification/phase9g5d/run-authorization-timeout-794baa938abb4ab585245c85bce3d536/` |
| Valid authorization | `18656977e9544ad7ab32c270bcc594f7` | `PASS_AUTHORIZED`; guest accepted matching run/challenge/evidence claims and reached `status=ACTIVE` | `build/verification/phase9g5d/run-authorized-18656977e9544ad7ab32c270bcc594f7/` |
| Forged signature | `f0a1d4b50f7d4e2f94e230d4587ca328` | `PASS_FORGED_SIGNATURE_REJECTED`; guest rejected the tampered frame before PCI probing/mapping or queue setup | `build/verification/phase9g5d/run-forged-signature-f0a1d4b50f7d4e2f94e230d4587ca328/` |

### Tests run

- `tests/Phase9G5D.ps1 -TimeoutSeconds 120`: exit 0; rebuilt the ordinary production kernel and canonical BIOS ISO, built host-only Ed25519 tooling, and ran all four exact-profile scenarios above.
- `tests/phase9g5c_ownership_test.py`: 11/11 regression tests passed.
- `tests/phase9g5d_auth_test.py`: RFC 8032 vector and valid-grant checks passed; all 18 negative authorization cases passed, covering forged signatures, unsigned/signed altered claims, wrong device/framebuffer/QEMU/firmware, malformed/truncated/oversized payloads, stale/cross-run/replayed grants, wrong key, unsupported profile/version/scope/result, and reserved-field errors.
- QEMU profile parser: the pinned argv case passed and all 9 disallowed CPU, seed/replay, disk, argument-alias/config-injection, firmware-profile, and serial-endpoint cases were rejected.
- Re-ran `verify_completed_bundle` on the final timeout, authorized, and forged-signature bundles; all three independently returned their expected PASS verdicts. The default-off bundle recorded `PASS_DEFAULT_OFF` with no verifier errors.
- Production kernel and canonical ISO builds succeeded. No UEFI, physical GPU, physical disk, or passthrough test was run.

The first integrated run after enabling activation exposed two verifier-only assumptions about QMP status names and the pre-grant gate snapshot. Those checks were corrected, the saved valid and timeout bundles reverified, and the complete suite then exited 0.

**Recommendation:** **GO** for the active VirtIO-GPU transport and display-discovery initialization demonstrated in the pinned BIOS/QEMU TCG profile, behind the authenticated gate. **NO-GO** for 2D resource/buffer submission and scanout changes until separately tested, and out of scope for UEFI, physical GPUs/disks, passthrough, Aero migration, and Phase 9G.6.
