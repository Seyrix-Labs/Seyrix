#include <seyrix/libc.h>
int print(const char *s) { size_t n=strlen(s), done=0; while (done<n) { int64_t r=write(1,s+done,n-done); if (r<=0) { return -1; } done+=(size_t)r; } return 0; }
int putchar(int c) { char ch=(char)c; return write(1,&ch,1)==1 ? c : -1; }
int puts(const char *s) { return print(s)<0 || putchar('\n')<0 ? -1 : 0; }
void print_integer(int64_t value) { char b[21]; size_t n=0; uint64_t u=value<0 ? (uint64_t)(-(value+1))+1 : (uint64_t)value; do { b[n++]=(char)('0'+u%10); u/=10; } while (u); if (value<0) { (void)putchar('-'); } while (n) { (void)putchar(b[--n]); } }
