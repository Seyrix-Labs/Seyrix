#include <seyrix/process.h>
#include <seyrix/vmm.h>
#include <seyrix/pmm.h>
#include <seyrix/boot.h>
bool process_startup(struct process *p, uint64_t *top, const struct process_args *args)
{
    unsigned int count = args ? args->count : 0, bytes = args ? args->bytes : 0;
    if (!p || !top || count > SEYRIX_ARG_MAX || bytes > SEYRIX_ARG_BYTES) { return false; }
    for (unsigned int i = 0; i < count; ++i) {
        if (args->offset[i] >= bytes) { return false; }
        unsigned int at = args->offset[i];
        while (at < bytes && args->text[at]) { ++at; }
        if (at == bytes) { return false; }
    }
    struct page_mapping m;
    uint64_t base = *top & ~UINT64_C(4095);
    if (!vmm_user_query(p->cr3, base, &m) || !m.user || !m.writable || m.executable) { return false; }
    unsigned char *dst = (unsigned char *)(boot_info.hhdm + m.physical);
    uint64_t strings = base + PAGE_SIZE - bytes;
    uint64_t rsp = (strings - (count + 2u) * sizeof(uint64_t)) & ~UINT64_C(15);
    if (rsp < base) { return false; }
    for (unsigned int i = 0; i < bytes; ++i) { dst[strings - base + i] = (unsigned char)args->text[i]; }
    uint64_t *words = (uint64_t *)(dst + rsp - base);
    words[0] = count;
    for (unsigned int i = 0; i < count; ++i) { words[i + 1] = strings + args->offset[i]; }
    words[count + 1] = 0; *top = rsp; return true;
}
