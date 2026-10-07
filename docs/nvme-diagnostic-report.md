# Temporary NVMe boot diagnostic verification

Verified on 2026-10-06:

- `tests/Phase7A.ps1`: PASS, scope `Phase0-7A full`. Existing wrappers and acceptance conditions were unchanged. The suites retain their recorded UEFI 64 MiB pre-kernel Limine limitation.
- `tests/NvmeDiagnosticHost.ps1`: PASS with diagnostics enabled and with NVMe disabled. The production driver fault harness captures framebuffer writes for checkpoints, RDY and command timeouts, fatal status, GPT failure and DMA quarantine. The disabled variant verifies zero PCI enumeration and DMA allocation.
- Diagnostic `-Phase7A -NvmeDiagnostic` QEMU boot: PASS, BIOS, 512-byte sectors, one controller and two namespaces. All requested BEGIN/OK checkpoints were checked in the live serial trace; GPT/PRP/partition stress and ownership recovery passed.
- Physical A/B USB images were built and structurally validated. No physical boot was performed.
- Normal kernel, ISO and USB image were restored; ELF and initramfs inspection passed.

Build switches and timeout behavior are documented in [nvme.md](nvme.md).
The full regression transcript is `nvme-diagnostic-regressions.log` at the repository root.
Full-chain results are `build/verification/phase7a/results.json`.
Additional evidence is `build/verification/nvme-diagnostic/results.json` and
`build/verification/nvme-diagnostic/qemu-diagnostic-serial.log`.
The two 128 MiB UEFI removable-media images are
`build/verification/nvme-diagnostic/nvme-A-enabled.img` and
`build/verification/nvme-diagnostic/nvme-B-disabled.img`.