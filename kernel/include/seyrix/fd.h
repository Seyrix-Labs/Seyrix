#ifndef SEYRIX_FD_H
#define SEYRIX_FD_H
#include <seyrix/process.h>
int fd_open(struct process *p, const char *path);
int fd_open_mode(struct process *,const char *,bool);
struct file *fd_get(struct process *p, uint64_t fd);
int fd_close(struct process *p, uint64_t fd);
void fd_cleanup(struct process *p);
#endif
