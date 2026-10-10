# Phase 7D verified Patriot Burst identity correction

The target-PC raw ATA IDENTIFY capture confirms canonical serial `7FEF070A0C0800285881` (20 characters). The former pin `7FEE070A0C0800285881` differs at index 3 and is rejected. Raw bytes at offsets 20–39:

`46 37 46 45 37 30 41 30 43 30 38 30 30 30 38 32 38 35 31 38`

Active build pins and image-generator manifests now use the verified serial. ATA parsing, trailing-padding normalization, exact comparison including termination, geometry, absent-WWN policy, capabilities, PCI `0000:02:00.1`, AHCI port 4, uniqueness and protected-disk restrictions are unchanged. The acceptance-image generator configuration is corrected for future use; it was not invoked.

## Diagnostic artifact

- Image: `build/physical-phase7d-optimized-auth-diagnostic-20261009-212008/seyrix-phase7d-optimized-auth-diagnostic-uefi.img`
- SHA-256: `2416292962C36C2649D857F62B60221998552EA05FC662FB563F56F0BF0AB8B0`
- Size: 134217728 bytes (128 MiB), x64 UEFI GPT/FAT32 ESP, optimized O2.
- Source snapshot, manifest, kernel map and QEMU evidence are alongside the image.
- IDENTIFY-only kernel: no write, flush, block authorization, scratch-write or destructive-confirmation symbols. Capability PASS rows describe production capability metadata, not enabled I/O callbacks.

## Regression evidence

`AhciHost.ps1`, `PhysicalBlockHost.ps1` and `StorageHost.ps1` pass. The physical raw capture matches the canonical pin, the old pin fails at index 3, every canonical byte mutation fails, and termination/normalization and identity/capability/protected-device contracts pass.

The optimized-image packaging checks and all five non-destructive QEMU diagnostic cases pass: default topology, USB keyboard, exact topology, exact topology with duplicate identity, and exact topology with the old serial. Exact corrected identity yields `complete_match_count = 1` and combined PASS. Old serial yields count 0 and combined FAIL. Duplicates yield count 2 and combined FAIL. Default PCI topology fails the controller predicate. Toshiba and Windows NVMe remain excluded. Every diagnostic run reports zero write/flush operations and unchanged backing-fixture hashes; keyboard navigation and IRQ-enabled idle pass.

Full current Phase 7D virtual-storage matrix is run via `tests/Phase7D.ps1 -SkipPriorRegressions`: all host gates plus BIOS/UEFI × Default/INTx × 512/4096 sectors, across four virtual backends, including restoration hashes. Older phase suites are not recursively rerun. No physical-write build or destructive acceptance suite is invoked. Logs: `phase7d-corrected-image.log` and `phase7d-corrected-regressions.log`.

The existing `build/physical-phase7d/seyrix-patriot-burst-write-acceptance-uefi.img` remains unchanged; its SHA-256 still matches its pre-existing manifest: `EDA05B76643AEDCFAE77C00F826DC50B6FBE4BE14187C28FB7847BC995BD06CF`.

## Target-PC instructions

1. Verify the diagnostic image SHA-256 with `Get-FileHash -Algorithm SHA256`.
2. Write this diagnostic image to a spare USB stick using a raw-image writer, carefully selecting the USB destination. Boot that USB using the target PC's x64 UEFI boot menu.
3. Wait for `AUTHORIZATION REPORT COMPLETE -- NO WRITE OR FLUSH; REVIEW READY`. Use Page Up, Page Down and End to review the report.
4. Record the Patriot rows: exact model `Patriot Burst`, serial `7FEF070A0C0800285881`, serial length 20, raw/canonical consistency PASS, 468862128 sectors, 512-byte sectors, WWN absent, FLUSH CACHE EXT supported, controller `0000:02:00.1`, port 4, and all required state/capability predicates PASS.
5. Confirm the Patriot has `complete_match = true`, `complete_match_count = 1`, and combined authorization PASS. Confirm protected disks fail selection. Save photos or serial output. Power down after recording the report.

Physical acceptance of this newly built image is NOT RUN and must be verified separately on the target PC. A diagnostic PASS does not authorize physical writes or flushes.
