# Read-only physical storage identity image

Artifact:
`build/physical-storage-identity/seyrix-storage-identity-uefi.img`

128 MiB raw image, x64 UEFI removable-media loader, normal startup, dedicated
`-PhysicalStorageIdentity` kernel. SHA256:
`5E600F019A823BBDDE727D78A0820C211856C004698599DA05D497F98263677D`.
The adjacent kernel ELF, link map and manifest preserve the identity build even
when the ordinary build output is subsequently restored.

Build with:

```powershell
.\scripts\New-PhysicalStorageIdentityImage.ps1
```

Boot this image to display each successfully identified AHCI/SATA device's
current `sataN` name, exact ATA model and serial, full 64-bit WWN when advertised,
sector count, logical sector size, AHCI controller PCI address and port. Model
and serial are enclosed in brackets so significant leading spaces remain visible;
only ATA's trailing space padding is removed. WWN absence is explicitly printed
as `NOT ADVERTISED`. Advertised FLUSH CACHE EXT support is shown from IDENTIFY
data without issuing a flush. The report remains on screen and is mirrored to
serial. No input or destructive confirmation is needed for identity reporting.

Record the Patriot Burst's actual serial, WWN availability/value, controller
address and port for the separate Phase7D write-image build. Do not substitute
the QEMU test identifiers or infer the hardware serial from `sata1` or capacity.
This identity image does not perform write acceptance testing.

The linked identity kernel contains no `block_write`, `block_flush`,
`block_set_writable`, AHCI write/flush callbacks, or destructive test entry point.
NVMe, VirtIO and USB driver sources are excluded entirely. AHCI command submission
and command construction accept only ATA IDENTIFY (0xEC); no media data command
is submitted. GPT scanning is skipped, no disk filesystem is mounted, no shell
is launched, and the kernel idles after printing cached identities. Every SATA
device is marked protected/read-only; the Windows NVMe is not initialized.
Firmware/UEFI boot-loader reads happen before this kernel policy.

The packaging script verifies absent forbidden symbols before creating the raw
image. `tests/PhysicalStorageIdentityQemu.ps1` boots that actual raw image under
UEFI with emulated Toshiba and exact-geometry Patriot SATA devices, plus a protected
NVMe. It verifies every requested identity field, full WWN, both ports and PCI
address, zero write/flush operations across SATA/NVMe/boot USB, and unchanged
SHA256 of the backing fixtures. Result: PASS. AHCI and generic block/GPT host
regressions also PASS. Evidence:
`build/verification/physical-storage-identity/serial.log` and `blockstats.json`.
Physical hardware boot has not been performed; no physical disk was written.
