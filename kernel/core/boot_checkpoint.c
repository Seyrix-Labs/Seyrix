#include <seyrix/boot_checkpoint.h>
#include <seyrix/arch.h>
#include <seyrix/framebuffer.h>
#include <seyrix/sync.h>
volatile struct boot_evidence boot_evidence;
volatile struct boot_record boot_records[128];
static const char *const names[] = {
    "none", "handoff", "framebuffer", "gdt", "early-idt", "tss", "idt",
    "responses", "pmm", "vmm", "paging", "acpi", "pci-config", "stack",
    "interrupts", "timer", "scheduler", "nvme", "ahci", "virtio", "vfs",
    "tty", "keyboard", "usb", "userspace", "shell", "pci-enumeration", "irq-live"
};
static void emit(enum boot_stage stage, enum boot_event event)
{
    static const char *const events[] = {"none", "enter", "done", "unavailable", "fatal"};
    (void)arch_serial_write("BOOT ");
    (void)arch_serial_write(names[stage]);
    (void)arch_serial_write(" ");
    (void)arch_serial_write(events[event]);
    (void)arch_serial_write("\n");
}
void boot_checkpoint(enum boot_stage stage, enum boot_event event)
{
    if (stage < BOOT_HANDOFF || stage > BOOT_IRQ_LIVE || event < BOOT_ENTER || event > BOOT_FATAL) { return; }
    irq_state flags=arch_irq_save();
    boot_evidence.magic=UINT64_C(0x5345595249583746);
    uint64_t sequence=boot_evidence.sequence+1;
    boot_records[(sequence-1)%128]=(struct boot_record){(uint32_t)sequence,(uint16_t)stage,(uint16_t)event};
    boot_evidence.stage=stage; boot_evidence.event=event;
    if (event==BOOT_DONE) { boot_evidence.last_completed=stage; boot_evidence.completed|=UINT64_C(1)<<stage; }
    if (event==BOOT_UNAVAILABLE) { boot_evidence.unavailable|=UINT64_C(1)<<stage; }
    boot_evidence.sequence=sequence;
    /* Direct bounded rendering; no console allocation or interrupt dependency. */
    /* Once TTY takes ownership, direct stores would invalidate its renderer
     * cache. Later driver diagnostics use the ordinary console; RAM/serial
     * checkpoint recording continues without painting over cached cells. */
    if (!(boot_evidence.completed&(UINT64_C(1)<<BOOT_TTY)) || event==BOOT_FATAL) {
        framebuffer_checkpoint_status(stage,event,(unsigned int)boot_evidence.last_completed);
    }
    emit(stage,event);
    arch_irq_restore(flags);
}
void boot_checkpoint_panic(void)
{
    enum boot_stage last=(enum boot_stage)boot_evidence.last_completed;
    boot_checkpoint((enum boot_stage)boot_evidence.stage,BOOT_FATAL);
    (void)arch_serial_write("BOOT last-completed ");
    (void)arch_serial_write(last<=BOOT_IRQ_LIVE ? names[last] : "none");
    (void)arch_serial_write("\n");
}
void boot_checkpoint_shell(uint64_t pid) { boot_evidence.shell_pid=pid; }
void boot_checkpoint_stdin(uint64_t pid)
{
    if (pid==boot_evidence.shell_pid && pid && !(boot_evidence.completed&(UINT64_C(1)<<BOOT_SHELL))) {
        boot_checkpoint(BOOT_USERSPACE,BOOT_DONE);
        boot_checkpoint(BOOT_SHELL,BOOT_ENTER);
        boot_checkpoint(BOOT_SHELL,BOOT_DONE);
    }
}
