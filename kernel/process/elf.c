#include <seyrix/elf.h>
#include <seyrix/vfs.h>
#include <seyrix/pmm.h>
#include <seyrix/vmm.h>
#include <seyrix/boot.h>
#include <seyrix/log.h>
#include <seyrix/process.h>
#include <seyrix/panic.h>
#include <seyrix/sync.h>
#define PT_LOAD 1u
#define PT_INTERP 3u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
struct ehdr { unsigned char ident[16]; uint16_t type, machine; uint32_t version; uint64_t entry, phoff, shoff; uint32_t flags; uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } __attribute__((packed));
struct phdr { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; } __attribute__((packed));
static bool span(size_t total, uint64_t offset, uint64_t size) { return offset <= total && size <= total - (size_t)offset; }
static bool rollback(struct process *p, unsigned int before)
{
    irq_state flags=arch_irq_save();
    while (p->mappings > before) { struct owned_mapping m = p->owned[--p->mappings]; if (!vmm_user_unmap(p->cr3, m.address) || !pmm_free_page(m.physical)) { kernel_panic("ELF rollback"); } p->owned[p->mappings]=(struct owned_mapping){0}; }
    arch_irq_restore(flags); return false;
}
static bool load(struct process *p, const void *image, struct file *file, size_t size, uint64_t *entry)
{
    if (!p || !p->pid || p->terminated || p->termination_pending || p->io_references || (!image && !file) || !entry || size < sizeof(struct ehdr)) { return false; }
    struct ehdr header;
    if (file) { if (vfs_read_at(file, 0, &header, sizeof(header)) != sizeof(header)) { return false; } }
    else { header = *(const struct ehdr *)image; }
    const struct ehdr *e = &header;
    if (size > 16u * 1024u * 1024u || e->phoff < sizeof(*e)) { return false; }
    if (e->ident[7] || e->ident[8] || e->flags) { return false; }
    for (unsigned int i = 9; i < 16; ++i) { if (e->ident[i]) { return false; } }
    if (e->ident[0] != 0x7f || e->ident[1] != 'E' || e->ident[2] != 'L' || e->ident[3] != 'F' || e->ident[4] != 2 || e->ident[5] != 1 || e->ident[6] != 1 || e->type != 2 || e->machine != 62 || e->version != 1 || e->ehsize != sizeof(*e) || e->phentsize != sizeof(struct phdr) || !e->phnum || !span(size, e->phoff, (uint64_t)e->phnum * e->phentsize)) { return false; }
    struct phdr ph[128];
    if (e->phnum > 128) { return false; }
    if (file) { if (vfs_read_at(file, e->phoff, ph, e->phnum * sizeof(*ph)) != (int64_t)(e->phnum * sizeof(*ph))) { return false; } }
    else { for (unsigned int i = 0; i < e->phnum; ++i) { ph[i] = ((const struct phdr *)((const unsigned char *)image + e->phoff))[i]; } }
    unsigned int before = p->mappings; bool has_load = false, entry_ok = false;
    /* Validate every header before allocating or reading segment payloads. */
    uint64_t pages = 0;
    for (unsigned int i = 0; i < e->phnum; ++i) {
        const struct phdr *s = &ph[i];
        if (!span(size, s->offset, s->filesz) || s->vaddr > UINT64_MAX - s->memsz) { return false; }
        if (s->type != PT_LOAD) {
            if (s->type != 0 && s->type != 4 && s->type != 6) { return false; }
            if (s->type == 6 && (s->offset != e->phoff || s->filesz != (uint64_t)e->phnum * sizeof(*ph))) { return false; }
            continue;
        }
        if (!s->memsz || s->filesz > s->memsz || s->vaddr < USER_MIN || s->vaddr >= USER_END || s->memsz > USER_END - s->vaddr ||
            (s->flags & ~7u) || !(s->flags & PF_R) || (s->flags & 3u) == 3u ||
            (s->align > 1 && ((s->align & (s->align - 1)) || ((s->vaddr - s->offset) & (s->align - 1))))) { return false; }
        uint64_t first = s->vaddr & ~UINT64_C(4095), last = (s->vaddr + s->memsz + 4095) & ~UINT64_C(4095);
        if (first < USER_STACK + PROCESS_THREADS * UINT64_C(0x10000) && last > USER_STACK) { return false; }
        pages += (last - first) / PAGE_SIZE;
        if (pages > PROCESS_MAPS - p->mappings) { return false; }
        for (unsigned int j = 0; j < i; ++j) {
            if (ph[j].type == PT_LOAD && first < ((ph[j].vaddr + ph[j].memsz + 4095) & ~UINT64_C(4095)) &&
                (ph[j].vaddr & ~UINT64_C(4095)) < last) { return false; }
        }
        for (uint64_t at = first; at < last; at += PAGE_SIZE) {
            struct page_mapping existing;
            if (vmm_user_query(p->cr3, at, &existing)) { return false; }
        }
        has_load = true;
        if ((s->flags & PF_X) && e->entry >= s->vaddr && e->entry - s->vaddr < s->filesz) { entry_ok = true; }
    }
    if (!has_load || !entry_ok) { return false; }
    for (unsigned int i = 0; i < e->phnum; ++i) {
        if (ph[i].type == PT_INTERP) { return rollback(p, before); }
        if (ph[i].type != PT_LOAD) { if (ph[i].type == 0 || ph[i].type == 4 || ph[i].type == 6) { continue; } return rollback(p, before); }
        const struct phdr *s = &ph[i];
        if ((s->flags & ~(PF_R | PF_W | PF_X)) || !(s->flags & PF_R) || ((s->flags & (PF_W | PF_X)) == (PF_W | PF_X)) || s->filesz > s->memsz || !span(size, s->offset, s->filesz) || s->vaddr > UINT64_MAX - s->memsz || s->vaddr < USER_MIN || s->vaddr + s->memsz > USER_END || (s->align > 1 && ((s->align & (s->align - 1)) || ((s->vaddr - s->offset) & (s->align - 1))))) { return rollback(p, before); }
        if (!s->memsz) { return rollback(p, before); }
        uint64_t first = s->vaddr & ~UINT64_C(4095), last = (s->vaddr + s->memsz + 4095) & ~UINT64_C(4095);
        if (first < USER_STACK + PROCESS_THREADS * UINT64_C(0x10000) && USER_STACK < last) { return rollback(p, before); }
        if (last < s->vaddr + s->memsz || (uint64_t)p->mappings + (last - first) / PAGE_SIZE > PROCESS_MAPS) { return rollback(p, before); }
        for (unsigned int j = 0; j < i; ++j) { if (ph[j].type == PT_LOAD && s->vaddr < ph[j].vaddr + ph[j].memsz && ph[j].vaddr < s->vaddr + s->memsz) { return rollback(p, before); } }
        for (uint64_t page = first; page < last; page += PAGE_SIZE) {
            uint64_t physical = pmm_alloc_page(); if (!physical) { return rollback(p, before); }
            unsigned char *dst = (unsigned char *)(boot_info.hhdm + physical);
            for (unsigned int z = 0; z < PAGE_SIZE; ++z) { dst[z] = 0; }
            uint64_t lo = page > s->vaddr ? page : s->vaddr, hi = page + PAGE_SIZE < s->vaddr + s->memsz ? page + PAGE_SIZE : s->vaddr + s->memsz;
            uint64_t file_end = s->vaddr + s->filesz;
            if (hi > file_end) { hi = file_end; }
            if (hi > lo) {
                size_t bytes = (size_t)(hi - lo);
                if (file) {
                    if (vfs_read_at(file, s->offset + lo - s->vaddr, dst + lo - page, bytes) != (int64_t)bytes) {
                        if (!pmm_free_page(physical)) { kernel_panic("ELF read rollback"); } return rollback(p, before);
                    }
                } else { for (uint64_t at = lo; at < hi; ++at) { dst[at - page] = ((const unsigned char *)image)[s->offset + at - s->vaddr]; } }
            }
            irq_state flags=arch_irq_save();
            bool mapped=vmm_user_map(p->cr3, page, physical, (s->flags & PF_W) != 0, (s->flags & PF_X) != 0);
            if (mapped) { p->owned[p->mappings++] = (struct owned_mapping){page, physical}; }
            arch_irq_restore(flags);
            if (!mapped) { if (!pmm_free_page(physical)) { kernel_panic("ELF frame rollback"); } return rollback(p, before); }
        }
        has_load = true; if ((s->flags & PF_X) && e->entry >= s->vaddr && e->entry < s->vaddr + s->memsz) { entry_ok = true; }
    }
    if (!has_load || !entry_ok) { return rollback(p, before); }
    *entry = e->entry; return true;
}

bool elf_load(struct process *p, const void *image, size_t size, uint64_t *entry) { return load(p, image, 0, size, entry); }
bool elf_load_file(struct process *p, struct file *file, uint64_t *entry) { return file && file->used && load(p, 0, file, (size_t)file->node->size, entry); }

static void fixture(unsigned char *image, size_t *size, unsigned int count)
{
    for (unsigned int i = 0; i < 512; ++i) { image[i] = 0; }
    struct ehdr *e = (struct ehdr *)image;
    e->ident[0] = 0x7f; e->ident[1] = 'E'; e->ident[2] = 'L'; e->ident[3] = 'F';
    e->ident[4] = 2; e->ident[5] = 1; e->ident[6] = 1; e->type = 2; e->machine = 62; e->version = 1;
    e->entry = USER_CODE; e->phoff = sizeof(*e); e->ehsize = sizeof(*e); e->phentsize = sizeof(struct phdr); e->phnum = (uint16_t)count;
    struct phdr *p = (struct phdr *)(image + sizeof(*e));
    p[0] = (struct phdr){.type=PT_LOAD,.flags=PF_R|PF_X,.offset=256,.vaddr=USER_CODE,.filesz=1,.memsz=1,.align=1};
    p[1] = p[0]; *size = sizeof(*e) + count * sizeof(*p); if (*size < 257) { *size = 257; }
}
static void expect_reject(unsigned char *image, size_t size)
{
    uint64_t baseline = pmm_free_count(), entry = 0;
    struct process *p = process_create();
    if (!p || elf_load(p, image, size, &entry) || p->mappings) { kernel_panic("ELF negative test accepted"); }
    process_terminate(p); process_reap();
    if (pmm_free_count() != baseline) { kernel_panic("ELF negative test leak"); }
}
void elf_self_test(void)
{
    unsigned char image[512]; size_t size; fixture(image, &size, 1); image[0] = 0;
    expect_reject(image, size);
    fixture(image, &size, 1); ((struct ehdr *)image)->machine = 3; expect_reject(image, size);
    fixture(image, &size, 1); ((struct ehdr *)image)->ident[4] = 1; expect_reject(image, size);
    fixture(image, &size, 1); ((struct ehdr *)image)->ident[5] = 2; expect_reject(image, size);
    fixture(image, &size, 1); expect_reject(image, sizeof(struct ehdr) - 1);
    fixture(image, &size, 1); expect_reject(image, sizeof(struct ehdr) + sizeof(struct phdr) - 1);
    fixture(image, &size, 1); ((struct phdr *)(image + sizeof(struct ehdr)))->filesz = 2; expect_reject(image, size);
    fixture(image, &size, 1); ((struct phdr *)(image + sizeof(struct ehdr)))->flags = PF_R|PF_W|PF_X; expect_reject(image, size);
    fixture(image, &size, 1); ((struct phdr *)(image + sizeof(struct ehdr)))->vaddr = USER_END; expect_reject(image, size);
    fixture(image, &size, 2); expect_reject(image, size);
    fixture(image, &size, 2); ((struct phdr *)(image + sizeof(struct ehdr)))[1].type = PT_INTERP; expect_reject(image, size);
    fixture(image, &size, 2); ((struct phdr *)(image + sizeof(struct ehdr)))[1].type = 2; expect_reject(image, size);
    fixture(image, &size, 1); ((struct ehdr *)image)->entry = USER_CODE + PAGE_SIZE; expect_reject(image, size);
    fixture(image, &size, 1); ((struct phdr *)(image + sizeof(struct ehdr)))->vaddr = USER_STACK; expect_reject(image, size);
    fixture(image, &size, 1); ((struct phdr *)(image + sizeof(struct ehdr)))->vaddr = USER_STACK + PAGE_SIZE; expect_reject(image, size);
    log_text("PASS: Phase5A ELF magic, class, endian, machine, truncation, dynamic, filesz, W+X, range, overlap and entry rejection with exact PMM recovery.\n");
}
