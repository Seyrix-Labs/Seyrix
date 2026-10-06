# Phase6B development report

Phase6B is **INCOMPLETE**. The current authorized scope is Phase6B.1 only:
real-boot ACPI validation and generic BSP LAPIC/IOAPIC/vector foundations.
Phase6B.1 is complete on supported pinned-bootloader targets; focused tests and
the full Phase0–6A regression chain passed. See [the Phase6B.1 report](phase6b1-report.md) for measured
firmware data, resource ownership, test artifacts and the pre-kernel UEFI 64 MiB
Limine limitation.

ACPI discovers validated RSDP/RSDT/XSDT, MADT and MCFG on actual BIOS/UEFI q35.
The firmware mapping failure was fixed without weakening table validation.
Generic architecture APIs provide BSP LAPIC operations, MADT-selected IOAPIC GSI
routing with polarity/trigger flags, and a shared dynamic vector allocator.
Controlled PIT delivery proves IOAPIC routing, repeated ISR/EOI, masking and exact
PMM recovery. Normal PIC/PIT/PS2 and existing USB MSI/MSI-X remain the compatibility
path and passed the full Phase0–6A wrapper.

Remaining Phase6B work is deferred: ECAM configuration/enumeration, firmware PCI
INTx routing (_PRT/link devices), generic PCI interrupt allocation, xHCI portability,
hub keyboard reachability and the broader compatibility matrix. MCFG is parsed
but no ECAM access is enabled. No xHCI/HID/USB hub code changed in Phase6B.1.

No new physical hardware results exist. No motherboard/vendor/PCI-ID quirk was
introduced. No unrelated Phase6 work, SMP, mouse/storage, networking, audio, GUI,
generic HID or ACPI power management was started. Phase6B acceptance remains open.
