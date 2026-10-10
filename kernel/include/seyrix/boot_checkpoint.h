#ifndef SEYRIX_BOOT_CHECKPOINT_H
#define SEYRIX_BOOT_CHECKPOINT_H
#include <stdint.h>
enum boot_stage {
    BOOT_HANDOFF=1, BOOT_FRAMEBUFFER, BOOT_GDT, BOOT_IDT_EARLY, BOOT_TSS,
    BOOT_IDT, BOOT_RESPONSES, BOOT_PMM, BOOT_VMM, BOOT_PAGING, BOOT_ACPI,
    BOOT_PCI_CONFIG, BOOT_STACK, BOOT_INTERRUPTS, BOOT_TIMER, BOOT_SCHEDULER,
    BOOT_NVME, BOOT_AHCI, BOOT_VIRTIO, BOOT_VFS, BOOT_TTY, BOOT_KEYBOARD,
    BOOT_USB, BOOT_USERSPACE, BOOT_SHELL, BOOT_PCI_ENUM, BOOT_IRQ_LIVE
};
enum boot_event { BOOT_ENTER=1, BOOT_DONE, BOOT_UNAVAILABLE, BOOT_FATAL };
/* Fixed RAM evidence survives console clears; no allocation or timer dependency. */
struct boot_evidence {
    uint64_t magic, sequence, stage, event, last_completed, completed, unavailable, shell_pid;
};
struct boot_record { uint32_t sequence; uint16_t stage, event; };
extern volatile struct boot_evidence boot_evidence;
extern volatile struct boot_record boot_records[128];
void boot_checkpoint(enum boot_stage, enum boot_event);
void boot_checkpoint_panic(void);
void boot_checkpoint_shell(uint64_t pid);
void boot_checkpoint_stdin(uint64_t pid);
#endif
