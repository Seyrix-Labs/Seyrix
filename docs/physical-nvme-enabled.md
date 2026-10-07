# Ordinary physical NVMe test image — 2026-10-07

The latest ordinary physical artifact adds `storage readtest` for actual read-path validation; use the [readtest image and instructions](physical-nvme-readtest.md). Physical NVMe support remains pending a successful hardware readtest.

Physical framebuffer/startup investigation is closed: the user confirms `console-01-prompt-untouched.img` displays real shell text and freezes correctly, and `console-00-ordinary-nvme-disabled.img` boots, displays the console and accepts keyboard input. Ordinary NVMe-disabled startup/rendering is physically PASS. This delivery returns to testing actual NVMe on the real machine.

## Image and on-screen check

Flash `build/verification/physical-nvme-enabled/seyrix-ordinary-nvme-enabled-uefi.img`. It is a freshly built 128 MiB GPT/FAT32 x64 UEFI removable-media raw image from the current tree, with normal NVMe initialization enabled, default IRQ selection and normal shell startup. EarlyFramebuffer, NVMe diagnostic mode, console visibility tracing, startup/descriptor checkpoints, all freeze selectors and regression/Phase 7A test modes are disabled. `SHA256SUMS.txt` and `artifacts.json` identify this exact image and matching ELF.

After the shell prompt appears, type **`storage`**. It prints a cached discovery inventory on the normal framebuffer console:

- Whether NVMe is enabled in this build.
- Discovered controller slots and PCI location (segment:bus:device.function, decimal); READY, FAILED or INACTIVE state.
- Registered namespace IDs and names such as `nvme0n1`.
- Block-device names, sector count and sector size.
- Published GPT partition names such as `nvme0n1p1`, parent device and first LBA.
- Totals for discovered/ready controllers, registered namespaces, root block devices and published GPT partitions.

`storage` is on demand; it does not alter the welcome screen or shell prompt, clear the console, reset/reinitialize hardware, submit NVMe commands, read disks, rescan GPT or mutate the block registry. It can be repeated after `clear`. Existing userspace syscall numbers remain unchanged; read-only `SEYRIX_SYS_STORAGE_INFO` is appended as number 13 and the shell exposes it as a builtin. The command only formats the driver's existing state and registry. There is no change to NVMe initialization, queue/IRQ ownership, timeouts, discovery, GPT validation/publication or shutdown architecture.

Controller totals are bounded by the existing two-controller limit; registered namespace limits remain eight per controller. FAILED controllers are distinguishable from no controller. Namespace totals refer to supported namespaces that registered a block device, not all namespace IDs a controller may advertise. GPT totals refer to successfully validated and published partition children, not unvalidated disk entries. Zero GPT partitions can mean absent or rejected GPT; it does not by itself mean that the controller or namespace failed. This report is discovery evidence; it is not a disk-write or filesystem-mount test.

For the physical report, record whether the prompt appears and keyboard input works, then the `storage` output: controller states/counts, namespace/device names and sizes, and partition count/names. If NVMe-enabled boot stops before the shell, record that result; do not treat the earlier NVMe-disabled physical PASS as NVMe support.

## Validation and status

The final build command is `./scripts/Build.ps1 -BootCheckpoint 0 -DescriptorCheckpoint 0 -StartupCheckpoint 0 -ConsoleVisibility 0` with no diagnostic, freeze, regression or NVMe-disable switches. Structural ELF and initramfs checks passed. The raw image was reopened and validated for GPT/FAT32/UEFI layout and exact included boot-file contents. Its ELF is identical to the ordinary kernel used for the runtime checks (the default inactive boot-stop value changes no compiled code with EarlyFramebuffer off).

The ordinary raw UEFI image passed QEMU shell `storage` tests for:

| Emulated controllers | Registered namespaces | GPT partitions | Sector size |
|---|---|---|---|
| 0 | 0 | 0 | 512 |
| 1 | 2 (NSIDs 1 and 3) | 4 | 512 |
| 2 | 3 | 6 | 4096 |

Repeated reports retained the same inventory without another namespace Identify sequence. Read-only GPT fixture hashes remained unchanged. The shell still launched `hello` and handled `clear`; normal framebuffer shell/hello/clear checks also passed with COM1 absent. Production NVMe fault/queue/timeout/cleanup host checks and block/GPT host checks passed. Screenshots, commands and serial logs are retained in the image's evidence directory. These are emulator and host results only; **physical NVMe discovery/support remains pending** until this image is booted and observed on hardware. No physical device was written by the agent.
