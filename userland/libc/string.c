#include <seyrix/libc.h>
size_t strlen(const char *s) { size_t n=0; while (s[n]) { ++n; } return n; }
int strcmp(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return (unsigned char)*a-(unsigned char)*b; }
int strncmp(const char *a,const char *b,size_t n) { for (size_t i=0;i<n;++i) { if (a[i]!=b[i] || !a[i]) { return (unsigned char)a[i]-(unsigned char)b[i]; } } return 0; }
void *memcpy(void *out,const void *in,size_t n) { unsigned char *d=out; const unsigned char *s=in; for (size_t i=0;i<n;++i) { d[i]=s[i]; } return out; }
void *memmove(void *out,const void *in,size_t n) { unsigned char *d=out; const unsigned char *s=in; if ((uintptr_t)d<(uintptr_t)s) { return memcpy(out,in,n); } while (n) { --n; d[n]=s[n]; } return out; }
void *memset(void *out,int value,size_t n) { unsigned char *d=out; for (size_t i=0;i<n;++i) { d[i]=(unsigned char)value; } return out; }
