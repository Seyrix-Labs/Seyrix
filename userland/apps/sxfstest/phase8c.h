/* Native acceptance uses only the existing filesystem ABI. */
#define CHECK(x) do { if (!(x)) { (void)print("SXFS8C assertion line: "); print_integer(__LINE__); (void)putchar('\n'); return 1; } } while (0)
static unsigned char bytes[4096],expected[4096];
static int same(const unsigned char *a,const unsigned char *b,size_t n)
{ for(size_t i=0;i<n;++i) { if(a[i]!=b[i]) { return 0; } } return 1; }
static unsigned char pattern(unsigned int i) { return (unsigned char)(i*37u+i/512u); }
int main(void)
{
    const char *path="/a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/large";
    int64_t file=open(path); int writer=file<0;
    if(writer) {
        CHECK(file==-SEYRIX_ERR_NOENT);
        char tree[64]={0}; unsigned int used=0;
        for(unsigned int level=0;level<16;++level) { tree[used++]='/'; tree[used++]=(char)('a'+level); tree[used]=0; CHECK(!mkdir(tree)); }
        CHECK(!create(path)); file=open_write(path); CHECK(file>=3);
        CHECK(write(file,(const void *)1,600)==-SEYRIX_ERR_FAULT);
        CHECK(write(file,bytes,4097)==-SEYRIX_ERR_NOSPC);
        for(unsigned int at=0;at<67108864;at+=4096) {
            for(unsigned int i=0;i<sizeof(bytes);++i) { bytes[i]=pattern(at+i); }
            CHECK(write(file,bytes,sizeof(bytes))==4096);
        }
        CHECK(write(file,"x",1)==-SEYRIX_ERR_NOSPC);
        CHECK(!close(file));
        for(unsigned int i=0;i<4096;++i) {
            char name[]="/object0000"; name[7]=(char)('0'+i/1000); name[8]=(char)('0'+(i/100)%10); name[9]=(char)('0'+(i/10)%10); name[10]=(char)('0'+i%10);
            CHECK(!create(name));
        }
        CHECK(!create("/temporary")); file=open_write("/temporary"); CHECK(file>=3);
        CHECK(write(file,"abcdef",6)==6); CHECK(!truncate_file("/temporary",3));
        CHECK(seek(file,0,2)==3); CHECK(write(file,"append",6)==6);
        CHECK(!seek(file,0,0)); CHECK(read(file,bytes,20)==9 && same(bytes,(const unsigned char *)"abcappend",9));
        CHECK(!truncate_file("/temporary",1000)); CHECK(seek(file,990,0)==990);
        CHECK(read(file,bytes,20)==10); for(unsigned int i=0;i<10;++i) { CHECK(!bytes[i]); }
        CHECK(remove_file("/temporary")==-SEYRIX_ERR_BUSY); CHECK(!close(file)); CHECK(!remove_file("/temporary"));
    } else { CHECK(!close(file)); }
    file=open(path); CHECK(file>=3); CHECK(seek(file,0,2)==67108864); CHECK(!seek(file,0,0));
    uint32_t checksum=2166136261u,wanted=2166136261u;
    for(unsigned int at=0;at<67108864;at+=4096) {
        CHECK(read(file,bytes,sizeof(bytes))==4096);
        for(unsigned int i=0;i<sizeof(bytes);++i) {
            expected[i]=pattern(at+i); checksum=(checksum^bytes[i])*16777619u; wanted=(wanted^expected[i])*16777619u;
        }
        CHECK(same(bytes,expected,sizeof(bytes)));
    }
    CHECK(checksum==wanted); CHECK(read(file,bytes,1)==0);
    CHECK(unmount()==-SEYRIX_ERR_BUSY); CHECK(!close(file));
    int64_t directory=opendir("/a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p"); CHECK(directory>=3); struct seyrix_dirent item;
    CHECK(readdir(directory,&item)==1 && !strcmp(item.name,"large") && item.size==67108864);
    CHECK(readdir(directory,&item)==0); CHECK(!close(directory));
    directory=opendir("/"); CHECK(directory>=3); unsigned int count=0;
    while(readdir(directory,&item)==1) { ++count; }
    /* Recovery may select the committed state before /temporary was deleted. */
    CHECK(count==4097 || (!writer && count==4098)); CHECK(!close(directory));
    if(count==4098) {
        file=open("/temporary"); CHECK(file>=3 && seek(file,0,2)==1000); CHECK(!close(file));
    }
    for(unsigned int i=0;i<4096;++i) {
        char name[]="/object0000"; name[7]=(char)('0'+i/1000); name[8]=(char)('0'+(i/100)%10); name[9]=(char)('0'+(i/10)%10); name[10]=(char)('0'+i%10);
        file=open(name); CHECK(file>=3 && seek(file,0,2)==0); CHECK(!close(file));
    }
    CHECK(!fs_control(3,0)); CHECK(!unmount()); CHECK(!fs_control(2,"virtio0"));
    file=open(path); CHECK(file>=3 && seek(file,0,2)==67108864); CHECK(!close(file));
    CHECK(create("/initramfs/forbidden")==-SEYRIX_ERR_ROFS);
    (void)print(writer ? "PASS: SXFS8C writer " : "PASS: SXFS8C reader ");
    (void)print("67108864 exact bytes, 4096 objects, depth 16, checksum "); print_integer(checksum); (void)putchar('\n');
    return 0;
}
