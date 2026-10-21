#ifndef SEYRIX_AERO_UI_PLACEMENT_NEW_HPP
#define SEYRIX_AERO_UI_PLACEMENT_NEW_HPP
#include <stddef.h>
void *operator new(size_t,void *address) noexcept;
void operator delete(void *,void *) noexcept;
#endif
