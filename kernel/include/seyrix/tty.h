#ifndef SEYRIX_TTY_H
#define SEYRIX_TTY_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
bool tty_runbound_line(char *,size_t);
void tty_init(void);
void tty_key(char c);
void tty_write(const char *data, size_t size);
void tty_clear(void);
int64_t tty_read(uint64_t destination, size_t size);
bool tty_ready(void);
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
bool tty_acceptance_confirmation(const char *);
#endif
#ifdef SEYRIX_PHYSICAL_WRITE
bool tty_physical_confirmation(void);
#endif
void tty_cancel(uint64_t pid);
uint64_t tty_blocks(void);
uint64_t tty_block_ticks(void);
bool tty_waiting(void);
#endif
