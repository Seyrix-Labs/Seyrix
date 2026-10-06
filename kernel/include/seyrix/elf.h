#ifndef SEYRIX_ELF_H
#define SEYRIX_ELF_H
#include <seyrix/process.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
bool elf_load(struct process *process, const void *image, size_t size, uint64_t *entry);
struct file;
bool elf_load_file(struct process *process, struct file *file, uint64_t *entry);
void elf_self_test(void);
#endif
