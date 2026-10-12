#include <seyrix/syscall.h>
#include <seyrix/fd.h>
#include <seyrix/vfs.h>
#include <seyrix/usercopy.h>
#include <seyrix/vmm.h>
int64_t tty_syscall(struct syscall_frame *, struct process *);
int64_t file_syscall(struct syscall_frame *f, struct process *p)
{
    if (f->rax == SEYRIX_SYS_OPEN) {
        if (f->rsi>1 || (f->rsi==1 && (!vfs_root() || !vfs_root()->write))) { return -SEYRIX_ERR_ROFS; }
        char path[VFS_PATH_MAX];
        for (unsigned int i = 0; i < sizeof(path); ++i) {
            if (f->rdi > UINT64_MAX - i || !usercopy_from(&path[i], f->rdi + i, 1)) { return -SEYRIX_ERR_FAULT; }
            if (!path[i]) { return fd_open_mode(p,path,f->rsi==1); }
        }
        return -SEYRIX_ERR_NAMETOOLONG;
    }
    if (f->rax == SEYRIX_SYS_CLOSE) { return fd_close(p, f->rdi); }
    if (f->rax == SEYRIX_SYS_READ && f->rdi < 3) { return tty_syscall(f,p); }
    struct file *file = fd_get(p, f->rdi);
    if (!file) { return -SEYRIX_ERR_BADF; }
    if (f->rax==SEYRIX_SYS_WRITE) {
        if (!file->writable || !file->node->fs->write) { return -SEYRIX_ERR_ROFS; }
#if defined(SEYRIX_PHASE8B) || defined(SEYRIX_PHASE8C)
        unsigned char bytes[4096];
#else
        unsigned char bytes[512];
#endif
        if (f->rdx>sizeof(bytes)) { return -SEYRIX_ERR_NOSPC; }
        if (f->rdx && !usercopy_from(bytes,f->rsi,(size_t)f->rdx)) { return -SEYRIX_ERR_FAULT; }
        int64_t n=vfs_write_at(file,file->offset,bytes,(size_t)f->rdx);
        if (n>0) { file->offset+=(uint64_t)n; } return n;
    }
    if (f->rax == SEYRIX_SYS_SEEK) {
        if (f->rdx > 2) { return -SEYRIX_ERR_INVAL; }
        return vfs_seek(file, (int64_t)f->rsi, (unsigned int)f->rdx);
    }
    uint64_t length = f->rdx, address = f->rsi;
    if (!length) { return 0; }
    if (address < SEYRIX_USER_MIN || address >= SEYRIX_USER_END || length > SEYRIX_USER_END - address) { return -SEYRIX_ERR_FAULT; }
    /* Validate the entire requested range before changing bytes or position. */
    for (uint64_t page = address & ~UINT64_C(4095); page < address + length; page += 4096) {
        struct page_mapping m;
        if (!vmm_user_query(p->cr3, page, &m) || !m.user || !m.writable) { return -SEYRIX_ERR_FAULT; }
    }
    #ifdef SEYRIX_PHASE8C
    unsigned char buffer[4096];
#else
    unsigned char buffer[256];
#endif
    uint64_t done = 0;
    while (done < length) {
        size_t chunk = length - done > sizeof(buffer) ? sizeof(buffer) : (size_t)(length - done);
        int64_t n = vfs_read_at(file, file->offset, buffer, chunk);
        if (n < 0) { return done ? (int64_t)done : n; }
        if (!n) { break; }
        if (!usercopy_to(address + done, buffer, (size_t)n)) { return done ? (int64_t)done : -SEYRIX_ERR_FAULT; }
        file->offset += (uint64_t)n; done += (uint64_t)n;
    }
    return (int64_t)done;
}
