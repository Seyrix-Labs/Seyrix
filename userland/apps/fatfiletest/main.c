#include <seyrix/libc.h>
#include <seyrix/syscall.h>
static void check(int condition,unsigned int line) { if (!condition) { (void)print("FAT filetest failed line "); print_integer(line); (void)putchar('\n'); exit((int)line); } }
#define CHECK(x) check((x),__LINE__)
int main(void)
{
    static unsigned char buffer[520];
    CHECK(open("/missing-file") == -SEYRIX_ERR_NOENT);
    CHECK(seyrix_syscall6(SEYRIX_SYS_OPEN,(uint64_t)"/hello.txt",1,0,0,0,0) == -SEYRIX_ERR_ROFS);
    int64_t fd=open("/tests/large.bin"); CHECK(fd==3);
    int64_t size=seek(fd,0,2); CHECK(size>0 && (size+17)%5==0);
    uint64_t sector=(uint64_t)(size+17)/5; CHECK(sector==512 || sector==4096);
    CHECK(seek(fd,(int64_t)sector-3,0)==(int64_t)sector-3);
    CHECK(read(fd,buffer,sizeof(buffer))==(int64_t)sizeof(buffer));
    for (unsigned int i=0;i<sizeof(buffer);++i) {
        uint64_t at=sector-3+i; CHECK(buffer[i]==(unsigned char)(at*37+at/251+19));
    }
    CHECK(seek(fd,0,2)==size && read(fd,buffer,1)==0);
    CHECK(seek(fd,INT64_MAX,1)==-SEYRIX_ERR_OVERFLOW);
    CHECK(read(fd,(void *)UINT64_C(0xffffffff80000000),1)==-SEYRIX_ERR_FAULT);
    CHECK(write(fd,buffer,1)==-SEYRIX_ERR_ROFS);
    /* Ordinary child apps do not hold PROCESS_CAP_MOUNT. The syscall must
     * preserve that boundary instead of reaching the VFS BUSY check. */
    CHECK(unmount()==-SEYRIX_ERR_ACCESS);
    CHECK(close(fd)==0 && close(fd)==-SEYRIX_ERR_BADF);
    for (unsigned int i=0;i<16;++i) { fd=open("/hello.txt"); CHECK(fd==3 && read(fd,buffer,sizeof(buffer))==28 && close(fd)==0); }
    for (unsigned int i=3;i<SEYRIX_FD_LIMIT;++i) { CHECK(open("/hello.txt")==i); }
    CHECK(open("/hello.txt")==-SEYRIX_ERR_MFILE);
    CHECK(close(7)==0 && open("/empty.txt")==7 && read(7,buffer,1)==0);
    (void)puts("PASS: FAT32 native descriptors, offsets, EOF, usercopy, read-only rejection and leaked-exit probe.");
    /* Deliberately leak 29 FAT32 handles; parent wait/process reap must close all. */
    return 0;
}
