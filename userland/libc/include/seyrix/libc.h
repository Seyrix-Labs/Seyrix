#ifndef SEYRIX_LIBC_H
#define SEYRIX_LIBC_H
#include <stddef.h>
#include <stdint.h>
#include <seyrix/abi.h>
#include <seyrix/display_abi.h>
#ifdef __cplusplus
extern "C" {
[[noreturn]] void exit(int status);
#else
_Noreturn void exit(int status);
#endif
int64_t getpid(void);
int64_t open(const char *path);
int64_t open_write(const char *);
int64_t fs_control(unsigned int,const char *);
int64_t create(const char *);
int64_t mkdir(const char *);
int64_t remove_file(const char *);
int64_t truncate_file(const char *,uint64_t);
int64_t close(int64_t fd);
int64_t read(int64_t fd, void *buffer, size_t size);
int64_t write(int64_t fd, const void *buffer, size_t size);
int64_t seek(int64_t fd, int64_t offset, unsigned int whence);
int64_t opendir(const char *path);
int64_t readdir(int64_t fd, struct seyrix_dirent *entry);
int64_t spawn(const char *path);
int64_t spawn_args(const char *path, unsigned int argc, const char *const argv[]);
int64_t wait(int64_t pid);
int64_t wait_nonblock(int64_t pid);
int64_t clear(void);
int64_t storage_info(void);
int64_t mount(const char *,const char *);
int64_t unmount(void);
int64_t storage_readtest(void);
int64_t storage_ahci(void);
int64_t seyrix_display(uint64_t operation, uint64_t handle, void *request);
int64_t power(unsigned int operation);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
void *memcpy(void *out, const void *in, size_t n);
void *memmove(void *out, const void *in, size_t n);
void *memset(void *out, int value, size_t n);
int puts(const char *s);
int putchar(int c);
int print(const char *s);
void print_integer(int64_t value);
#ifdef __cplusplus
}
#endif
#endif
