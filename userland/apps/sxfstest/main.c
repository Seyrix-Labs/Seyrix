#include <seyrix/libc.h>
#include <seyrix/syscall.h>
#ifdef SEYRIX_PHASE8C
#include "phase8c.h"
#elif defined(SEYRIX_PHASE8B)
#include "phase8b.h"
#else
#define CHECK(x) do { if (!(x)) { (void)print("SXFS assertion line: "); print_integer(__LINE__); (void)putchar('\n'); return 1; } } while (0)
int main(void)
{
    char buffer[512];
    int64_t persistent=open("/acceptance/file"); CHECK(persistent>=3);
    CHECK(read(persistent,buffer,sizeof(buffer))==21 && !strncmp(buffer,"sxfs-persist-20261011",21));
    CHECK(unmount()==-SEYRIX_ERR_BUSY); CHECK(!close(persistent));
    CHECK(fs_control(2,"virtio0")==-SEYRIX_ERR_BUSY);
    CHECK(create((const char *)1)==-SEYRIX_ERR_FAULT);
    CHECK(create("/initramfs/forbidden")==-SEYRIX_ERR_ROFS);
    CHECK(!create("/handles")); int64_t writer=open_write("/handles"),reader=open("/handles");
    CHECK(writer>=3 && reader>=3 && writer!=reader);
    CHECK(write(writer,(const void *)1,3)==-SEYRIX_ERR_FAULT);
    CHECK(write(writer,buffer,513)==-SEYRIX_ERR_NOSPC);
    CHECK(write(writer,"abcdef",6)==6); CHECK(seek(reader,0,2)==6);
    CHECK(write(reader,"x",1)==-SEYRIX_ERR_ROFS);
    CHECK(remove_file("/handles")==-SEYRIX_ERR_BUSY); CHECK(unmount()==-SEYRIX_ERR_BUSY);
    CHECK(!truncate_file("/handles",2)); CHECK(seek(reader,0,2)==2);
    CHECK(!seek(reader,0,0)); CHECK(read(reader,buffer,sizeof(buffer))==2 && buffer[0]=='a' && buffer[1]=='b');
    CHECK(!close(writer)); CHECK(!close(reader));
    CHECK(read(reader,buffer,1)==-SEYRIX_ERR_BADF); CHECK(!remove_file("/handles"));
    CHECK(!create("/handles")); writer=open_write("/handles"); CHECK(writer>=3);
    CHECK(!seek(writer,0,2));
    for (unsigned int i=0;i<sizeof(buffer);++i) { buffer[i]=(char)i; }
    CHECK(write(writer,buffer,sizeof(buffer))==512); CHECK(write(writer,"x",1)==-SEYRIX_ERR_NOSPC);
    CHECK(!close(writer)); CHECK(!remove_file("/handles"));
    CHECK(!mkdir("/tree")); CHECK(!create("/tree/child"));
    CHECK(remove_file("/tree")==-SEYRIX_ERR_BUSY);
    int64_t directory=opendir("/tree"); CHECK(directory>=3); struct seyrix_dirent entry;
    CHECK(readdir(directory,&entry)==1 && !strcmp(entry.name,"child")); CHECK(readdir(directory,&entry)==0);
    CHECK(!close(directory)); CHECK(!remove_file("/tree/child")); CHECK(!remove_file("/tree"));
    /* Existing acceptance directory/file occupy two of fifteen slots. */
    for (unsigned int i=0;i<13;++i) { char path[]="/slot-a"; path[6]=(char)('a'+i); CHECK(!create(path)); }
    CHECK(create("/full")==-SEYRIX_ERR_NOSPC);
    for (unsigned int i=0;i<13;++i) { char path[]="/slot-a"; path[6]=(char)('a'+i); CHECK(!remove_file(path)); }
    CHECK(!fs_control(3,0)); CHECK(!unmount()); CHECK(!fs_control(2,"virtio0"));
    persistent=open("/acceptance/file"); CHECK(persistent>=3);
    CHECK(read(persistent,buffer,sizeof(buffer))==21 && !strncmp(buffer,"sxfs-persist-20261011",21)); CHECK(!close(persistent));
    (void)puts("PASS: SXFS native syscalls pointers/rights/active references/live sizes/stale descriptors/reuse/directories/full/remount.");
    return 0;
}
#endif
