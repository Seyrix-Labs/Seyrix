#ifndef SEYRIX_MEMORY_H
#define SEYRIX_MEMORY_H
#include <stddef.h>
void *memcpy(void *,const void *,size_t);
void *memset(void *,int,size_t);
static inline int memcmp(const void *a,const void *b,size_t n)
{
    const unsigned char *x=a,*y=b;
    for (size_t i=0;i<n;++i) { if (x[i]!=y[i]) { return x[i]<y[i] ? -1 : 1; } }
    return 0;
}
#endif
