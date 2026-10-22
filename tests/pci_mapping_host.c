#include <seyrix/pci_mapping.h>
#include <seyrix/boot.h>
#include <seyrix/arch.h>
#include <seyrix/sync.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>

struct boot_info boot_info;

struct mapped_page { uint64_t virtual_address, physical_address; bool active; };
static struct mapped_page mapped[16];
static unsigned int map_successes;
static int map_fail_after=-1;
static uint64_t unmap_fail_address=UINT64_MAX;

irq_state arch_irq_save(void) { return 0; }
void arch_irq_restore(irq_state flags) { (void)flags; }
bool irq_in_dispatch(void) { return false; }
unsigned int arch_physical_address_bits(void) { return 48; }
uint64_t pmm_free_count(void) { return 4096; }
static bool resource_quarantined;
bool pci_resource_probe_quarantined(struct pci_device device)
{ (void)device; return resource_quarantined; }

bool vmm_map_device_page(uint64_t virtual_address,uint64_t physical_address)
{
    if (map_fail_after>=0 && map_successes>=(unsigned int)map_fail_after) { return false; }
    for (unsigned int i=0;i<16;++i) {
        if (mapped[i].active && mapped[i].virtual_address==virtual_address) { return false; }
    }
    for (unsigned int i=0;i<16;++i) {
        if (!mapped[i].active) {
            mapped[i]=(struct mapped_page){virtual_address,physical_address,true};
            ++map_successes;
            return true;
        }
    }
    return false;
}

bool vmm_unmap_page(uint64_t virtual_address)
{
    if (virtual_address==unmap_fail_address) { return false; }
    for (unsigned int i=0;i<16;++i) {
        if (mapped[i].active && mapped[i].virtual_address==virtual_address) {
            mapped[i].active=false;
            return true;
        }
    }
    return false;
}

static unsigned int mapped_count(void)
{
    unsigned int count=0;
    for (unsigned int i=0;i<16;++i) { count+=mapped[i].active; }
    return count;
}

static struct pci_device test_device(void)
{
    struct pci_device device={0};
    device.segment=0; device.bus=2; device.device=3; device.function=0;
    device.bars[0]=(struct pci_bar){
        .base=UINT64_C(0xf0000000),.assigned=true,.size_known=true,.wide=true
    };
    return device;
}

#define CHECK(value) do { if (!(value)) { return __LINE__; } } while (0)
__declspec(dllexport) int validate_pci_mapping(void)
{
    struct pci_device device=test_device();
    struct pci_bar bar=device.bars[0]; bar.size=UINT64_C(0x10000);
    const uint64_t va=UINT64_C(0xffffffffac100000);
    struct pci_mapping owner={0},borrow={0},stale={0},other={0};

    struct pci_bar unknown=bar; unknown.size_known=false;
    CHECK(!pci_map_bar(device,0,&unknown,0,4096,va,&other));
    resource_quarantined=true;
    CHECK(!pci_map_bar(device,0,&bar,0,4096,va,&other));
    resource_quarantined=false;
    struct pci_bar subpage=bar; subpage.size=128;
    CHECK(!pci_map_bar(device,0,&subpage,0,16,va,&other));
    boot_info.count=1;
    boot_info.regions[0]=(struct memory_region){bar.base,4096,MEMORY_USABLE};
    CHECK(!pci_map_bar(device,0,&bar,0,4096,va,&other));
    boot_info.count=0;

    CHECK(!pci_map_bar(device,0,&bar,bar.size-8,16,va,&other));
    CHECK(pci_map_bar(device,0,&bar,0xff0,32,va,&owner));
    CHECK(owner.pages==2 && pci_bar_mapping_pages()==2 && mapped_count()==2);
    CHECK(pci_map_bar(device,0,&bar,0xff0,32,va+0x10000,&borrow));
    CHECK(borrow.borrowed && !borrow.pages && borrow.pointer==owner.pointer);
    stale=borrow;
    CHECK(!pci_unmap_bar(&owner) && pci_bar_mapping_pages()==2);
    CHECK(pci_unmap_bar(&borrow) && !pci_unmap_bar(&stale));
    CHECK(pci_unmap_bar(&owner) && !pci_bar_mapping_pages() && !mapped_count());

    CHECK(pci_map_bar(device,0,&bar,0x1000,4096,va,&owner));
    CHECK(!pci_map_bar(device,0,&bar,0x1800,4096,va+0x10000,&other));
    struct pci_device foreign=device; ++foreign.device;
    CHECK(!pci_map_bar(foreign,0,&bar,0x1000,4096,va+0x10000,&other));
    CHECK(!pci_map_bar(device,0,&bar,0x3000,4096,va,&other));
    CHECK(pci_unmap_bar(&owner));

    map_fail_after=1; map_successes=0;
    CHECK(!pci_map_bar(device,0,&bar,0xff0,32,va,&other));
    CHECK(!pci_bar_mapping_pages() && !mapped_count());
    map_fail_after=-1;
    CHECK(pci_map_bar(device,0,&bar,0xff0,32,va,&owner));
    CHECK(pci_unmap_bar(&owner));

    /* Failed rollback may leave a leaf PTE. Quarantine the whole resource span. */
    map_fail_after=1; map_successes=0; unmap_fail_address=va;
    CHECK(!pci_map_bar(device,0,&bar,0xff0,32,va,&other));
    CHECK(pci_bar_mapping_pages()==1 && mapped_count()==1);
    map_fail_after=-1; unmap_fail_address=UINT64_MAX;
    CHECK(!pci_map_bar(device,0,&bar,0xff0,32,va+0x20000,&other));
    CHECK(!pci_map_bar(device,0,&bar,0xff0,32,va,&other));
    CHECK(pci_bar_mapping_pages()==1 && mapped_count()==1);
    return 0;
}
