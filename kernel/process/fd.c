#include <seyrix/fd.h>
#include <seyrix/vfs.h>
int fd_open(struct process *p, const char *path)
{ return fd_open_mode(p,path,false); }
int fd_open_mode(struct process *p,const char *path,bool writable)
{
    for (unsigned int i = 3; i < SEYRIX_FD_LIMIT; ++i) {
        if (!p->fds[i]) {
            struct file *f = 0; int error = vfs_open_mode(path, &f,writable);
            if (error) { return error; }
            p->fds[i] = f; return (int)i;
        }
    }
    return -SEYRIX_ERR_MFILE;
}
struct file *fd_get(struct process *p, uint64_t fd) { return fd < SEYRIX_FD_LIMIT ? p->fds[fd] : 0; }
int fd_close(struct process *p, uint64_t fd)
{
    struct file *f = fd_get(p, fd);
    if (!f) { return -SEYRIX_ERR_BADF; }
    p->fds[fd] = 0; vfs_close(f); return 0;
}
void fd_cleanup(struct process *p)
{
    for (unsigned int i = 0; i < SEYRIX_FD_LIMIT; ++i) { if (p->fds[i]) { (void)fd_close(p, i); } }
}
