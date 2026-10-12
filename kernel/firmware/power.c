#include <seyrix/power.h>
#include <seyrix/acpi.h>
#include <seyrix/boot.h>
#include <seyrix/tty.h>
#include <seyrix/arch.h>
#include <seyrix/sync.h>
#include <seyrix/vmm.h>
#include <seyrix/nvme.h>
#include <seyrix/ahci.h>
#include <seyrix/virtio_block.h>
#include <seyrix/xhci.h>
#include <seyrix/framebuffer.h>
#include <seyrix/abi.h>
#ifdef SEYRIX_PHASE8A
#include <seyrix/sxfs_kernel.h>
#endif
#include "../arch/x86_64/io.h"
#define POWER_MMIO UINT64_C(0xffffffffaa000000)
static bool requested;
static void say(const char *s){size_t n=0;while(s[n])++n;tty_write(s,n);}
static void number(unsigned int v){char d[10];unsigned int n=0;do{d[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)tty_write(&d[--n],1);}
static unsigned int bytes(const struct acpi_gas *g){return g->access?1u<<(g->access-1):(g->width+7u)/8u;}
static bool register_io(const struct acpi_gas *g,uint32_t *value,bool write)
{
    unsigned int n=bytes(g);
    if(g->space==1){uint16_t p=(uint16_t)g->address;if(write){if(n==1)outb(p,(uint8_t)*value);else if(n==2)outw(p,(uint16_t)*value);else outl(p,*value);}else{*value=n==1?inb(p):n==2?inw(p):inl(p);}return true;}
    uint64_t page=g->address&~UINT64_C(4095),off=g->address-page;
    if(!vmm_map_device_page(POWER_MMIO,page))return false;
    __asm__ volatile("mfence":::"memory");
    volatile void *p=(volatile void *)(POWER_MMIO+off);
    if(write){if(n==1)*(volatile uint8_t*)p=(uint8_t)*value;else if(n==2)*(volatile uint16_t*)p=(uint16_t)*value;else *(volatile uint32_t*)p=*value;}
    else {*value=n==1?*(volatile uint8_t*)p:n==2?*(volatile uint16_t*)p:*(volatile uint32_t*)p;}
    __asm__ volatile("mfence":::"memory"); bool ok=vmm_unmap_page(POWER_MMIO);return ok;
}
static void checkpoint(const char *controller,const char *stage,const char *state)
{
    const char *parts[]={"POWER CHECKPOINT: ",controller," / ",stage," / ",state,"\n"};
    for(unsigned int i=0;i<7;++i)for(const char*p=parts[i];*p;++p)framebuffer_console_put(*p);
}
static void report_result(struct shutdown_result r)
{
    const char *state=r.state==SHUTDOWN_SUCCESS?"success":r.state==SHUTDOWN_DEFERRED?"deferred":r.state==SHUTDOWN_TIMEOUT?"timeout":"failed";
    say("Power controller result: ");say(r.controller);say(" identity=");number(r.identity);say(" stage=");say(r.stage);say(" state=");say(state);say(" native=");number(r.native_error);say(r.dma_quarantined?" DMA=quarantined\n":" DMA=inactive\n");
    checkpoint(r.controller,r.stage,state);
}
static bool quiesce(void)
{
    checkpoint("AHCI","shutdown","begin");struct shutdown_result a=ahci_shutdown();report_result(a);if(!shutdown_safe(a))return false;
#ifndef SEYRIX_STORAGE_IDENTITY
    /* Isolated identity/acceptance images do not compile these drivers. */
    checkpoint("NVMe","shutdown","begin");struct shutdown_result n=nvme_shutdown();report_result(n);if(!shutdown_safe(n))return false;
    checkpoint("VirtIO Block","shutdown","begin");struct shutdown_result v=virtio_block_shutdown();report_result(v);if(!shutdown_safe(v))return false;
#endif
#if !defined(SEYRIX_STORAGE_IDENTITY) || defined(SEYRIX_AUTH_DIAGNOSTIC)
    checkpoint("xHCI","shutdown","begin");struct shutdown_result x=xhci_shutdown();report_result(x);return shutdown_safe(x);
#else
    return true;
#endif
}
static void pause(void){for(volatile unsigned int i=0;i<10000000u;++i)__asm__ volatile("pause");}
static bool acpi_reset(void){const struct acpi_platform*p=acpi_get_platform();if(!p||!p->has_reset||p->reset.width!=8||(p->reset.access!=0&&p->reset.access!=1)||bytes(&p->reset)!=1)return false;uint32_t v=p->reset_value;return register_io(&p->reset,&v,true);}
static bool acpi_off(void)
{
    const struct acpi_platform*p=acpi_get_platform();if(!p||!p->has_s5||!p->pm1a.address)return false;
    uint32_t a;if(!register_io(&p->pm1a,&a,false))return false;a=(a&~(7u<<10))|((uint32_t)p->s5_a<<10)|(1u<<13);if(!register_io(&p->pm1a,&a,true))return false;
    if(p->has_pm1b){uint32_t b;if(!register_io(&p->pm1b,&b,false))return false;b=(b&~(7u<<10))|((uint32_t)p->s5_b<<10)|(1u<<13);if(!register_io(&p->pm1b,&b,true))return false;}return true;
}
static bool kbd_reset(void){for(unsigned int i=0;i<65536;++i){if(!(inb(0x64)&2)){outb(0x64,0xfe);return true;}__asm__ volatile("pause");}return false;}
static void pci_reset(void){outb(0xcf9,0x02);outb(0xcf9,0x06);}
void power_status(void)
{
    const struct acpi_platform*p=acpi_get_platform();
    say(boot_info.uefi?"Boot mode: UEFI\n":"Boot mode: BIOS\n");
    if(p){say("ACPI: validated, revision ");number(p->revision);say("\n");}else say("ACPI: unavailable\n");
    say(p&&p->has_fadt?"FADT: validated\n":"FADT: unavailable or invalid\n");
    say(p&&p->has_reset?"ACPI reset: validated, untested\n":"ACPI reset: unavailable\n");
    say(p&&p->has_s5&&p->pm1a.address?"ACPI S5: validated, untested\n":"ACPI S5: unavailable\n");
    say("UEFI runtime: unavailable (runtime mapping not established)\nUEFI firmware setup: unavailable\n");
    say(p&&p->has_reset?"Selected reboot: ACPI reset, then i8042/PCI reset fallbacks\n":"Selected reboot: i8042, then PCI reset fallback\n");
    say(p&&p->has_s5&&p->pm1a.address?"Selected shutdown: ACPI S5\n":"Selected shutdown: unavailable\n");
    power_storage_status();
}
int power_request(bool shutdown,bool firmware)
{
    irq_state f=arch_irq_save();if(requested){arch_irq_restore(f);say("Power operation already in progress.\n");return -SEYRIX_ERR_BUSY;}requested=true;arch_irq_restore(f);
    if(firmware){requested=false;say(boot_info.uefi?"UEFI firmware setup unavailable: runtime variable services are not safely mapped.\n":"UEFI firmware setup requires UEFI boot.\n");return -SEYRIX_ERR_NOSYS;}
#ifdef SEYRIX_PHASE8A
    if (!vfs_power_begin()) { requested=false; say("Power refused: filesystem operation in progress.\n"); return -SEYRIX_ERR_BUSY; }
    if (!sxfs_power_ready()) { vfs_power_end(); requested=false; say("Power refused: unmount SXFS cleanly before power transition.\n"); return -SEYRIX_ERR_BUSY; }
#endif
    say("Power: synchronizing writable storage.\n");if(!power_storage_sync()){
#ifdef SEYRIX_PHASE8A
        vfs_power_end();
#endif
        requested=false;say("Power operation refused: writable storage synchronization failed; see per-device diagnostics above.\n");return -SEYRIX_ERR_IO;}
    say("Power: storage synchronized; quiescing devices. Filesystem dirty-page durability is not implemented.\n");
    if(!quiesce()){checkpoint("power","unsafe controller quiescence","halt");say("Power operation refused: controller quiescence was not confirmed; DMA quarantined where required. Writes remain frozen.\n");arch_disable_interrupts();arch_halt();}
    arch_disable_interrupts();
    if(shutdown){checkpoint("ACPI S5","write","begin");bool issued=acpi_off();checkpoint("ACPI S5","write",issued?"issued-unconfirmed":"rejected");if(issued){pause();}say("Shutdown failed: issued writes did not produce a confirmed shutdown; system halted.\n");arch_halt();}
    checkpoint("ACPI reset","write","begin");bool ar=acpi_reset();checkpoint("ACPI reset","write",ar?"issued-unconfirmed":"rejected");if(ar)pause();
    checkpoint("i8042 reset","write","begin");bool kr=kbd_reset();checkpoint("i8042 reset","write",kr?"issued-unconfirmed":"timeout");if(kr)pause();
    checkpoint("PCI reset","write","begin");pci_reset();checkpoint("PCI reset","write","issued-unconfirmed");pause();say("Reboot failed: safe mechanisms exhausted without confirmed reset; system halted.\n");arch_halt();
}
