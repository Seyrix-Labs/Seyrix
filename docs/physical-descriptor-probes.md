# Stage 3 to Stage 4 physical descriptor probes

**Superseding physical evidence (2026-10-07):** the user reports descriptor 01 PASS and descriptor 20 PASS. The full descriptor initialization interval is physically viable and is closed for further investigation. The earlier progressive Stage-11 black screen does not establish a Stage-3→4 failure. Continue with [independently frozen stages 4–11](physical-frozen-framebuffer.md); the investigation narrative below is historical.

Physical classifications supplied by the user: rebuilt 60b876c PASS, clean ec9bc8e PASS (shell and USB), entry Stage 3 PASS (yellow), progressive Stage 4 path FAIL (blank with monitor active). This rules out the committed 60b876c-to-ec9bc8e change as a sufficient cause on this machine. The working-tree/diagnostic path still needs physical localization. No PMM, CR3, PCI, ACPI or storage investigation is part of this follow-up.

## Flash order and code

Use the `.img` files in `build/verification/physical-descriptors/`. Each freezes with CLI/HLT at the selected boundary, and cannot execute a later clear. The top strip retains three completed entry stages; the second strip at one-quarter screen height gives the boundary number, 32 bits MSB first, white=1 and black=0. RGB is also unique. Exception red/panic pink codes retain their previous meanings.

| ID | Boundary | RGB |
|---|---|---|
| 01 | Before GDT pointer construction/static-table validation | 85,129,169 |
| 02 | After GDT pointer construction/static-table validation | 138,34,114 |
| 03 | Before lgdt | 191,131,59 |
| 04 | After lgdt | 52,36,196 |
| 05 | Before far return + SS/DS/ES/FS/GS reload | 105,133,141 |
| 06 | After far return + SS/DS/ES/FS/GS reload | 158,38,86 |
| 07 | Before diagnostic IDT construction + lidt | 211,135,223 |
| 08 | After diagnostic IDT construction + lidt | 72,40,168 |
| 09 | Before IA32_KERNEL_GS_BASE wrmsr | 125,137,113 |
| 10 | After IA32_KERNEL_GS_BASE wrmsr | 178,42,58 |
| 11 | Before TSS fields + descriptor construction | 39,139,195 |
| 12 | After TSS fields + descriptor construction | 92,44,140 |
| 13 | Before ltr + str | 145,141,85 |
| 14 | After ltr + str | 198,46,222 |
| 15 | Before normal IDT construction | 59,143,167 |
| 16 | After normal IDT construction | 112,48,112 |
| 17 | Before normal lidt + sidt | 165,145,57 |
| 18 | After normal lidt + sidt | 218,50,194 |
| 19 | Before final descriptor validation | 79,147,139 |
| 20 | After final descriptor validation | 132,52,84 |

Execution order: **01,02,03,04,05,06,07,08,11,09,10,12,13,14,15,16,17,18,19,20**. WRMSR is inside TSS initialization; its placement has not been changed. GDT entries are static initialized data: 01/02 bracket GDTR construction and original user-descriptor validation, not a newly introduced runtime GDT builder. 17/18 bracket the existing adjacent LIDT/SIDT instruction group; 13/14 bracket LTR/STR.

Start with 01. If it displays, 06 and 08 are useful coarse splits. Test each before/after pair around the first failure. A successful before image and failing after image isolates that instruction group, not automatically its exact instruction. If 01 fails, the gap before arch_gdt_init remains: UART initialization, repeated inherited framebuffer validation/metadata copy and serial-only logging. These images do not bypass that gap.

## Changed source

Added `-DescriptorCheckpoint 1..20` (requires `-EarlyFramebufferDiagnostic -BootCheckpoint 0`), direct fill/freeze helper, C descriptor boundary calls and ABI-aligned assembly calls around LGDT and segment reload. The normal build compiles these calls out. A distinct diagnostic IDT array in this mode keeps exception capture intact while normal IDT gates are built. Final diagnostic validation checks GDTR, IDTR, CS/SS, TR=56, busy TSS descriptor and I/O-map boundary. The existing 9-entry GDT, selectors, syscall entries and WRMSR placement remain unchanged. Corrected a stale TSS slot comment.

## Blanking audit

Between entry Stage 3 and descriptor completion, serial initialization/logging makes no framebuffer store. framebuffer_early repeats safe validation and copies the descriptor; its legacy checkpoint returns without painting in diagnostic builds. Descriptor initialization writes GDT/TSS/IDT and GS state, not framebuffer pixels. The new checkpoint helper is the only intentional framebuffer fill on this interval, besides safe panic/exception output. No explicit black framebuffer clear was found. Monitor backlight is not proof of continuing CPU execution; an exception before a usable IDT can still leave it active. An accidental alias/store or fault cannot be excluded by source inspection alone.

Compared with 60b876c, clean HEAD adds slots5/6 for SYSRET, moves the TSS from slots5/6 to7/8 and selector40 to56, and adds GS-base WRMSR. Physical clean HEAD passes, so these changes alone are not proven defective. Diagnostic IDT installation is an additional working-tree change. The probe preserves it after GDT/segment setup and before WRMSR/LTR, using IST0 until the TSS is available. Faults in LGDT/segment reload cannot safely be guaranteed captured before that IDT exists.

## Reproduce and evidence

`tests/DescriptorFramebuffer.ps1` builds and structurally validates each raw image, checks exact visible pixels and boundary bits with COM1 absent, records SHA256 and per-image results, then restores the ordinary ELF/ISO/raw image. `artifacts.json` records artifacts and physical status; `descriptor-framebuffer.log` records validation. QEMU success is harness/instrumentation evidence only.
