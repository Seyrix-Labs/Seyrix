#include <seyrix/boot_checkpoint.h>
#include <seyrix/syscall.h>
#include <seyrix/tty.h>
#include <seyrix/fd.h>
#include <seyrix/vfs.h>
#include <seyrix/usercopy.h>
#include <seyrix/vmm.h>
int64_t file_syscall(struct syscall_frame *,struct process *);
int64_t tty_syscall(struct syscall_frame *f, struct process *p)
{
    if (f->rax == SEYRIX_SYS_TTY_CLEAR) {
        if (!p->stdio) { return -SEYRIX_ERR_BADF; }
        tty_clear(); return 0;
    }
    if (f->rdi < 3) {
        if (!p->stdio || (f->rax == SEYRIX_SYS_READ ? f->rdi != 0 : f->rdi == 0)) { return -SEYRIX_ERR_BADF; }
    } else {
        if (!fd_get(p,f->rdi)) { return -SEYRIX_ERR_BADF; }
        return file_syscall(f,p);
    }
    uint64_t size = f->rdx, at = f->rsi;
    if (!size) { return 0; }
    if (size > 65536) { return -SEYRIX_ERR_INVAL; }
    if (at < SEYRIX_USER_MIN || at >= SEYRIX_USER_END || size > SEYRIX_USER_END-at) { return -SEYRIX_ERR_FAULT; }
    for (uint64_t page = at & ~UINT64_C(4095); page < at+size; page += 4096) {
        struct page_mapping m;
        if (!vmm_user_query(p->cr3,page,&m) || !m.user || (f->rax == SEYRIX_SYS_READ && !m.writable)) { return -SEYRIX_ERR_FAULT; }
    }
    if (f->rax == SEYRIX_SYS_READ) { boot_checkpoint_stdin(p->pid); return tty_read(at,(size_t)size); }
    char buffer[256]; uint64_t done = 0;
    while (done < size) {
        size_t n = size-done > sizeof(buffer) ? sizeof(buffer) : (size_t)(size-done);
        if (!usercopy_from(buffer,at+done,n)) { return done ? (int64_t)done : -SEYRIX_ERR_FAULT; }
        tty_write(buffer,n); done += n;
    }
    return (int64_t)done;
}
