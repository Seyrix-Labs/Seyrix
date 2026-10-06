#ifndef SEYRIX_USERCOPY_H
#define SEYRIX_USERCOPY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
bool usercopy_from(void *destination, uint64_t source, size_t length);
bool usercopy_to(uint64_t destination, const void *source, size_t length);
bool usercopy_test(void);
#endif
