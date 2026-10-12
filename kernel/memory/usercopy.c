#include <seyrix/usercopy.h>
#include <seyrix/process.h>
#include <seyrix/vmm.h>
#include <seyrix/boot.h>
#include <seyrix/scheduler.h>
#include <seyrix/pmm.h>
#include <seyrix/sync.h>

static bool range(uint64_t address, size_t length)
{
    if (!length) { return address >= USER_MIN && address <= USER_END; }
    if (address > UINT64_MAX - (uint64_t)length || address < USER_MIN || address >= USER_END) { return false; }
    uint64_t end = address + (uint64_t)length;
    if (end > USER_END || end <= address) { return false; }
    return address <= UINT64_C(0x00007fffffffffff) && end - 1 <= UINT64_C(0x00007fffffffffff);
}
static bool transfer(uint64_t user, void *kernel, size_t length, bool to_user)
{
    irq_state flags = arch_irq_save(); bool ok = false;
    struct process *p = thread_current_process();
    if ((!kernel && length) || !p || p->terminated || !range(user, length)) { goto done; }
    /* Validate every page before copying: a bad tail must not mutate a prefix. */
    if (length) {
        for (uint64_t page = user & ~UINT64_C(4095); page < user + length; page += PAGE_SIZE) {
            struct page_mapping m;
            if (!vmm_user_query(p->cr3, page, &m) || (to_user && !m.writable)) { goto done; }
        }
    }
    size_t done = 0;
    while (done < length) {
        uint64_t at = user + done, page = at & ~UINT64_C(4095);
        struct page_mapping mapping;
        if (!vmm_user_query(p->cr3, page, &mapping) || !mapping.user || (to_user && !mapping.writable)) { goto done; }
        size_t offset = (size_t)(at & 4095), chunk = PAGE_SIZE - offset;
        if (chunk > length - done) { chunk = length - done; }
        unsigned char *physical = (unsigned char *)(boot_info.hhdm + mapping.physical + offset);
        unsigned char *bytes = (unsigned char *)kernel + done;
        for (size_t i = 0; i < chunk; ++i) { if (to_user) { physical[i] = bytes[i]; } else { bytes[i] = physical[i]; } }
        done += chunk;
    }
    ok = true;
done:
    arch_irq_restore(flags); return ok;
}
bool usercopy_from(void *destination, uint64_t source, size_t length) { return transfer(source, destination, length, false); }
bool usercopy_to(uint64_t destination, const void *source, size_t length) { return transfer(destination, (void *)source, length, true); }
