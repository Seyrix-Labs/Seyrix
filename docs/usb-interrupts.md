# Phase 6A BSP USB interrupt delivery

Physical evidence identified an unroutable legacy PIC INTx line after successful
xHCI reset/readiness on both controllers. No enumeration failure was observed.

Selection is MSI-X -> MSI -> exclusive routable legacy INTx. There are no
controller device-ID checks and no guessed firmware routes. Generic IRQ ownership
allocates message vectors from the shared 0x50..0xef pool (excluding 0x80), separately from PIC vectors 0x20..0x2f,
INT128 (0x80), exceptions and LAPIC spurious (0xff). Message delivery acknowledges
only the LAPIC; PIT/PS2 continue through the 8259 PIC. Generic message masking is
software dispatch gating; generic PCI IRQ handles mask/disable the device first.
Message vector reservations remain for the controller's permanent lifetime,
including quarantine, so posted messages cannot reach another owner.

The LAPIC initializes lazily on the bootstrap CPU. CPUID/MSR checks establish
APIC support and BSP identity. IA32_APIC_BASE provides the MMIO address, mapped
supervisor RW/NX/UC. Existing x2APIC mode is retained and uses APIC MSRs; APIC IDs
above 255 are rejected because conventional MSI cannot encode them. No secondary
CPU is started. Local timer/performance/thermal/error/CMCI sources are masked;
LINT0 uses PIC ExtINT virtual wire, firmware LINT1 NMI is preserved, TPR is zero,
and SVR enables the LAPIC with vector 0xff. Spurious delivery receives no EOI.

MSI address is 0xfee00000 | (BSP APIC ID << 12), physical destination, fixed
delivery. Data contains only the allocated vector (edge trigger). MSI uses one
message (MME=0), writes the upper address as zero for 64-bit capability layouts,
and handles optional mask registers. MSI-X validates table/PBA BIR, paired BAR
indices, offsets, lengths, overlap, physical limits and register/RAM aliases.
Containing table pages are mapped UC through generic PCI BAR helpers.
With MSI-X disabled and function-masked, all entries are masked, entry zero is
programmed, posted writes are read back, and MSI-X is enabled under function mask.
The selected entry/function is unmasked only after rings and generic ownership
are ready. Other entries remain masked. PCI INTx is disabled for message routes.
Quarantine disables PCI interrupt modes and DMA before gating the generic route.

All controller waits retain tick and iteration bounds. ISR work is bounded to
64 events; no allocation or device enumeration occurs in the ISR. Framebuffer
milestones show supported modes, selected vector, LAPIC mode, controller run,
connected root port, first ISR, first transfer event, descriptor, HID interface,
endpoint configuration, first HID report and TTY delivery. ISR and polled-event
counts are independent; ISR count is printed after enumeration and first key.

Diagnostic image only:

```powershell
./scripts/Build.ps1 -UsbPoll
./scripts/New-Image.ps1
./scripts/New-UsbImage.ps1
```

This suppresses IMAN.IE during enumeration, polls completions with IF disabled,
and allows a bounded five-second/100-million-iteration report window after
enumeration. It prints polled-event and real ISR counts separately, then restores
IMAN.IE. Successful descriptors/reports with zero ISRs demonstrate DMA/transfer
success while interrupt delivery is suppressed. The normal build never consumes
completion events by polling. Restore with Build.ps1 without -UsbPoll and rebuild
both images. Diagnostic mode is never evidence of working interrupt routing.

Automated checks: tests/Phase6A.ps1 retains the complete Phase0-5C chain, USB
negative tests, original INTx USB shell cases, memory/UEFI/full-speed/raw-image
checks. It adds MSI-only, MSI-X-only and both-capability preference cases under
BIOS and UEFI, PS/2 shell input after LAPIC/MSI-X initialization, and a bounded
polling image check followed by normal kernel/ISO/raw USB image restoration.

Register-layout reference:
[Linux PCI definitions](https://raw.githubusercontent.com/torvalds/linux/master/include/uapi/linux/pci_regs.h).
Controller reference: [Intel xHCI 1.2b](https://cdrdv2-public.intel.com/625472/625472_xHCI_Rev1_2b.pdf).
Physical keyboard acceptance remains outstanding.

BSP message/address and LVT layout cross-check:
[Linux x86 APIC implementation](https://raw.githubusercontent.com/torvalds/linux/master/arch/x86/kernel/apic/apic.c).

Phase6B.2 moves PCI message programming and lifetime management into
pci-interrupts.md's generic service. xHCI consumes a masked opaque handle and
publishes its unchanged event rings before enabling it. Unpublished vectors are
reclaimable; released published vectors remain quarantined. The old exclusive
PIC fallback remains, and full modern PCI INTx routing is deferred to Phase6B.3.
