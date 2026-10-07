# Independently frozen EarlyFramebuffer images — 2026-10-07

**Completed physical results:** the user reports stages 5,7,9,11 all PASS with their exact cyan/violet/white/dark-green colors. Boot validation through timer/interrupt bootstrap is closed. Continue with [post-Stage-11 startup checkpoints](physical-startup-framebuffer.md); the pending classifications and suggested test order below describe the earlier delivery.

Physical evidence supplied by the user: `descriptor-01-before-gdt.img` PASS and `descriptor-20-after-validation.img` PASS. The descriptor initialization interval 01–20 is physically viable. GDT, LGDT, segment reload, diagnostic IDT, WRMSR, TSS, LTR, normal IDT, LIDT and final descriptor validation are closed for this localization task.

The earlier progressive Stage-11 image left an active monitor with a black framebuffer. That observation does not identify a Stage-3→4 failure. It is superseded as boundary evidence by independently frozen checkpoints.

Artifacts are in `build/verification/physical-frozen-framebuffer/`. Each image is a separate complete 128 MiB GPT/FAT32 x64 UEFI removable-media build, with `-EarlyFramebufferDiagnostic -BootCheckpoint N -DisableNvme`, descriptor checkpoint 0, normal test mode and no regression mode. The selected checkpoint disables interrupts before painting, completes direct volatile framebuffer stores and SFENCE, then enters the existing CLI/HLT loop before serial logging or any later continuation. Prior stages still execute in normal order. Normal builds retain inert probe hooks; architecture, checkpoint locations and Phase 7A remain unchanged. This is instrumentation, not a proposed fix.

Start with the coarse images in this order:

| Stage | Image | RGB | Completed boundary |
|---|---|---|---|
| 5 | `stage-05-boot-validation-complete.img` | 0,255,255 cyan | Boot memory/module validation |
| 7 | `stage-07-mapping-prepared.img` | 128,0,255 violet | PMM and replacement page tables/framebuffer mapping preparation |
| 9 | `stage-09-translation-validation-complete.img` | 255,255,255 white | CR3 switch and post-switch framebuffer translation validation |
| 11 | `stage-11-pre-storage-continuation.img` | 0,128,0 dark green | ACPI/PCI configuration, guarded stack, IRQ/timer bootstrap; before syscall/scheduler/storage continuation |

The eleven-cell strip at one-eighth screen height has N white cells and the remaining cells black. Each frozen image must retain its selected color/strip. Red exception and pink panic output retain existing code-strip meanings. A blank, unexpected earlier color or failure screen is a failure to confirm the selected checkpoint; record the actual screen, not just monitor activity.

Intermediate images are already included, so no rebuild is needed after a physical coarse failure:

| First coarse failure | Intermediate image | Interpretation |
|---|---|---|
| 5 | `stage-04-descriptors-complete.img` (lime 0,255,0) | If 4 passes, isolate 4→5 boot validation. If 4 fails, record the gap after the passing descriptor-20 boundary; do not reopen descriptor initialization. |
| 7, with 5 passing | `stage-06-pmm-complete.img` (blue 0,80,255) | 6 fails: 5→6 PMM; 6 passes: 6→7 mapping preparation. |
| 9, with 7 passing | `stage-08-cr3-safe-translations.img` (magenta 255,0,255) | 8 fails: 7→8 CR3 switch/safe active translations; 8 passes: 8→9 validation acknowledgement/paint. Stage 8 already requires safe active framebuffer translations before painting. |
| 11, with 9 passing | `stage-10-irq-subsystem-complete.img` (teal 0,128,128) | 10 fails: 9→10 ACPI/PCI, guarded-stack entry and IRQ bootstrap; 10 passes: 10→11 timer/interrupt bootstrap. |

All physical stage classifications remain pending. QEMU results only establish instrumentation behavior, not physical success. The builder runs coarse stages 5,7,9,11 first, then 4,6,8,10; validates image structure and included file contents, checks displayed RGB and strip with COM1 absent, and checks frame stability. Per-stage folders contain screenshots, commands and results. `artifacts.json` and `SHA256SUMS.txt` identify the raw images; matching ELF files are retained. Normal ELF/ISO/raw deliverables are restored in `finally`.

Reproduce with `./tests/FrozenFramebuffer.ps1`; output is recorded in `frozen-framebuffer.log` for this run. No physical device is written.
