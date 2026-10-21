#include <seyrix/syscall.h>
#include <seyrix/fd.h>
#include <seyrix/vfs.h>
#include <seyrix/elf.h>
#include <seyrix/usercopy.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>
#ifdef SEYRIX_PHASE8A
#include <seyrix/initramfs.h>
#endif
int64_t native_syscall(struct syscall_frame *f, struct process *p)
{
    bool inherit = f->rax == SEYRIX_SYS_SPAWN_IPC;
    if (inherit && !ipc_owned(p,f->r10)) { return -SEYRIX_ERR_BADF; }
    if (f->rax == SEYRIX_SYS_WAIT) {
        if (f->rsi==0) { return process_wait(f->rdi); }
        if (f->rsi==SEYRIX_WAIT_NOHANG) { return process_wait_nonblock(f->rdi); }
        return -SEYRIX_ERR_INVAL;
    }
    if (f->rax == SEYRIX_SYS_READDIR) {
        struct file *file = fd_get(p,f->rdi); struct seyrix_dirent entry;
        if (!file) { return -SEYRIX_ERR_BADF; }
        int n = vfs_readdir(file,&entry);
        if (n <= 0) { return n; }
        if (!usercopy_to(f->rsi,&entry,sizeof(entry))) { return -SEYRIX_ERR_FAULT; }
        ++file->offset; return 1;
    }
    char path[VFS_PATH_MAX]; bool ended = false;
    for (unsigned int i = 0; i < sizeof(path); ++i) {
        if (f->rdi > UINT64_MAX-i || !usercopy_from(&path[i],f->rdi+i,1)) { return -SEYRIX_ERR_FAULT; }
        if (!path[i]) { ended = true; break; }
    }
    if (!ended) { return -SEYRIX_ERR_NAMETOOLONG; }
    if (f->rax == SEYRIX_SYS_OPENDIR) {
        for (unsigned int i = 3; i < SEYRIX_FD_LIMIT; ++i) {
            if (!p->fds[i]) { struct file *file = 0; int n = vfs_opendir(path,&file); if (n) { return n; } p->fds[i]=file; return i; }
        }
        return -SEYRIX_ERR_MFILE;
    }
    struct process_args args = {0};
    if (f->rsi > SEYRIX_ARG_MAX) { return -SEYRIX_ERR_2BIG; }
    args.count = (unsigned int)f->rsi;
    for (unsigned int i = 0; i < args.count; ++i) {
        uint64_t pointer;
        if (f->rdx > UINT64_MAX - i * sizeof(pointer) ||
            !usercopy_from(&pointer, f->rdx + i * sizeof(pointer), sizeof(pointer))) { return -SEYRIX_ERR_FAULT; }
        args.offset[i] = args.bytes;
        for (;;) {
            if (args.bytes == SEYRIX_ARG_BYTES) { return -SEYRIX_ERR_2BIG; }
            char c;
            if (!usercopy_from(&c, pointer, 1)) { return -SEYRIX_ERR_FAULT; }
            args.text[args.bytes++] = c;
            if (!c) { break; }
            if (pointer == UINT64_MAX) { return -SEYRIX_ERR_FAULT; }
            ++pointer;
        }
    }
    struct file *file = 0; int error = vfs_open(path,&file);
    if (error) { return error; }
    if (file->node->fs->executable && !file->node->fs->executable(file->node)) {
        vfs_close(file); return -SEYRIX_ERR_ACCESS;
    }
    struct process *child = process_create(); uint64_t entry;
    if (!child) { vfs_close(file); return -SEYRIX_ERR_NOMEM; }
    log_hex("AERO_ELF_LOAD_BEGIN pid=",child->pid);
    /* Ordinary shell launches may request graphics through the existing
     * grant. IPC-spawned clients receive only their moved IPC handle. */
    child->capabilities = inherit ? 0 : p->capabilities & PROCESS_CAP_GRAPHICS;
#ifdef SEYRIX_PHASE8A
    /* Isolated test kernels explicitly grant the immutable boot fixture only. */
    if (initramfs_fixture_admin(file->node)) {
        child->capabilities |= p->capabilities & (PROCESS_CAP_MOUNT | PROCESS_CAP_FS_ADMIN);
    }
#endif
    bool loaded = elf_load_file(child,file,&entry); vfs_close(file);
    log_hex("AERO_ELF_LOAD_END pid=",child->pid);
    log_hex("AERO_ELF_MAPPING_PAGES=",child->mappings);
    if (p->termination_pending || p->terminated) { loaded = false; }
    irq_state flags = arch_irq_save();
    bool authorized = !inherit || ipc_owned(p,f->r10);
    uint64_t thread = loaded && authorized ? thread_create_user_args(child,entry,&args) : 0;
    if (thread && inherit && !ipc_move(p,child,f->r10)) {
        process_terminate(child); thread = 0;
    }
    if (thread) { child->parent_pid = p->pid; }
    uint64_t pid = child->pid;
    if(thread) { log_hex("AERO_PROCESS_CREATED pid=",pid); }
    arch_irq_restore(flags);
    if (!loaded || !thread) {
        process_terminate(child); thread_reap(); process_reap();
        return !authorized ? -SEYRIX_ERR_BADF : loaded ? -SEYRIX_ERR_NOMEM : -SEYRIX_ERR_NOEXEC;
    }
    return (int64_t)pid;
}
