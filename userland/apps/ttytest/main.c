#include <seyrix/libc.h>
#include <seyrix/syscall.h>
static void check_at(int condition,int line) { if (!condition) { (void)print("Phase5C assertion failed: "); print_integer(line); (void)putchar('\n'); exit(line); } }
#define check(c) check_at((c),__LINE__)
static char pages[8192] __attribute__((aligned(4096)));
static int64_t raw(uint64_t n,uint64_t a,uint64_t b,uint64_t c) { return seyrix_syscall6(n,a,b,c,0,0,0); }
int main(void)
{
    char b[16];
    check(write(1,"stdout verified\n",16)==16);
    check(write(2,"stderr verified\n",16)==16);
    check(write(0,b,1)==-SEYRIX_ERR_BADF);
    check(read(1,b,1)==-SEYRIX_ERR_BADF && read(2,b,1)==-SEYRIX_ERR_BADF);
    check(close(0)==-SEYRIX_ERR_BADF && close(1)==-SEYRIX_ERR_BADF && close(2)==-SEYRIX_ERR_BADF);
    check(write(99,b,1)==-SEYRIX_ERR_BADF);
    check(write(1,(void *)UINT64_C(0xffffffff80000000),1)==-SEYRIX_ERR_FAULT);
    check(write(1,(void *)UINT64_C(0x50000000),1)==-SEYRIX_ERR_FAULT);
    check(write(1,0,0)==0);
    check(write(1,b,65537)==-SEYRIX_ERR_INVAL);
    memcpy(pages+4092,"cross-page\n",11);
    check(write(1,pages+4092,11)==11);
    check(write(1,pages+8191,2)==-SEYRIX_ERR_FAULT);
    int64_t fd=open("/etc/seyrix-release"); check(fd>=3);
    check(write(fd,b,1)==-SEYRIX_ERR_ROFS);
    struct seyrix_dirent entry,second;
    check(readdir(fd,&entry)==-SEYRIX_ERR_NOTDIR); check(close(fd)==0);
    check(opendir("/missing")==-SEYRIX_ERR_NOENT);
    check(opendir("/bin/hello")==-SEYRIX_ERR_NOTDIR);
    check(readdir(99,&entry)==-SEYRIX_ERR_BADF);
    fd=opendir("/"); int64_t other=opendir("/"); check(fd>=3 && other>=3);
    check(readdir(fd,(void *)UINT64_C(0xffffffff80000000))==-SEYRIX_ERR_FAULT);
    check(readdir(fd,&entry)==1 && readdir(other,&second)==1 && !strcmp(entry.name,second.name));
    unsigned int count=1; int64_t n;
    while ((n=readdir(fd,&entry))==1) { ++count; }
    check(n==0 && count==3 && readdir(fd,&entry)==0);
    check(close(fd)==0 && close(other)==0);
    check(spawn("/missing")==-SEYRIX_ERR_NOENT);
    check(spawn("/etc")==-SEYRIX_ERR_ISDIR);
    check(spawn("/etc/seyrix-release")==-SEYRIX_ERR_NOEXEC);
    check(spawn((void *)UINT64_C(0xffffffff80000000))==-SEYRIX_ERR_FAULT);
    check(wait(0)==-SEYRIX_ERR_CHILD && wait(999999)==-SEYRIX_ERR_CHILD);
    int64_t running=spawn("/bin/ttyprogress"); check(running>0);
    (void)puts("stdin blocking test ready");
    check(read(0,b,2)==2 && b[0]=='o' && b[1]=='k');
    check(read(0,b,sizeof(b))==1 && b[0]=='\n');
    check(wait(running)==47);
    int64_t pid=spawn("/bin/hello"); check(pid>0 && wait(pid)==0 && wait(pid)==-SEYRIX_ERR_CHILD);
    pid=spawn("/bin/ttyfault"); check(pid>0 && wait(pid)==134);
    int64_t children[12]; unsigned int total=0;
    for (;total<12;++total) { children[total]=spawn("/bin/hello"); if (children[total]<0) { break; } }
    check(total>0 && total<12 && children[total]==-SEYRIX_ERR_NOMEM);
    (void)print("Phase5C exhausted children: "); print_integer(total); (void)putchar('\n');
    for (unsigned int i=0;i<total;++i) { check(wait(children[i])==0); }
    for (unsigned int i=0;i<30;++i) { pid=spawn("/bin/hello"); check(pid>0 && wait(pid)==0); }
    check(raw(SEYRIX_SYS_READDIR,99,(uint64_t)&entry,0)==-SEYRIX_ERR_BADF);
    (void)puts("Phase5C native negative tests passed");
    return 0;
}
