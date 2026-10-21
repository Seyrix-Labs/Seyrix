#include <stddef.h>

void *operator new(size_t,void *address) noexcept { return address; }
void operator delete(void *,void *) noexcept {}
