#include <seyrix/syscall.h>
#include <seyrix/fd.h>
#include <seyrix/vfs.h>
#include <seyrix/elf.h>
#include <seyrix/usercopy.h>
#include <seyrix/scheduler.h>
int64_t native_syscall(struct syscall_frame *f, struct process *p)
{
    if (f->rax == SEYRIX_SYS_WAIT) { return process_wait(f->rdi); }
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
    struct file *file = 0; int error = vfs_open(path,&file);
    if (error) { return error; }
    struct process *child = process_create(); uint64_t entry;
    if (!child) { vfs_close(file); return -SEYRIX_ERR_NOMEM; }
    bool loaded = elf_load_file(child,file,&entry); vfs_close(file);
    if (!loaded || !thread_create_user(child,entry)) {
        process_terminate(child); thread_reap(); process_reap(); return loaded ? -SEYRIX_ERR_NOMEM : -SEYRIX_ERR_NOEXEC;
    }
    child->parent_pid = p->pid;
    return (int64_t)child->pid;
}
