#include <seyrix/libc.h>
#include <seyrix/syscall.h>
#include <stdbool.h>
#define LINE 256u
#define ARGS 16u
static void error(const char *s) { (void)write(2,s,strlen(s)); }
static void fs_result(int64_t r)
{ (void)print("Filesystem result: "); print_integer(r); (void)putchar('\n'); }
static void list(const char *path, int info)
{
    int64_t fd=opendir(path);
    if (fd<0) { error("Cannot open directory.\n"); return; }
    struct seyrix_dirent entry; int64_t n;
    while ((n=readdir(fd,&entry))>0) {
        (void)print(entry.name);
        if (entry.type) { (void)print("/"); }
        if (info) { (void)print(" "); print_integer((int64_t)entry.size); }
        (void)putchar('\n');
    }
    if (n<0) { error("Directory read failed.\n"); }
    (void)close(fd);
}
static void cat(const char *path)
{
    int64_t fd=open(path); char b[256]; int64_t n;
    if (fd<0) { error("Cannot open file.\n"); return; }
    while ((n=read(fd,b,sizeof(b)))>0) { if (write(1,b,(size_t)n)!=n) { break; } }
    if (n<0) { error("File read failed.\n"); }
    (void)close(fd);
}
static void info(const char *path)
{
    int64_t fd=open(path);
    if (fd == -SEYRIX_ERR_ISDIR) { list(path,1); return; }
    if (fd < 0) { error("Cannot inspect path.\n"); return; }
    int64_t size=seek(fd,0,2);
    (void)print(path); (void)print(" file bytes: "); print_integer(size); (void)putchar('\n');
    (void)close(fd);
}
static void checksum(const char *path)
{
    int64_t fd=open(path),n; static unsigned char buffer[4096]; uint64_t hash=UINT64_C(14695981039346656037),bytes=0;
    if (fd<0) { error("Cannot open file.\n"); return; }
    while ((n=read(fd,buffer,sizeof(buffer)))>0) {
        for (int64_t i=0;i<n;++i) { hash^=buffer[i]; hash*=UINT64_C(1099511628211); } bytes+=(uint64_t)n;
    }
    (void)close(fd); if (n<0) { error("Checksum read failed.\n"); return; }
    char hex[17]; const char digits[]="0123456789abcdef";
    for (unsigned int i=0;i<16;++i) { hex[15-i]=digits[hash&15]; hash>>=4; } hex[16]=0;
    (void)print("FNV1a64 "); (void)print(hex); (void)print(" bytes "); print_integer((int64_t)bytes); (void)putchar('\n');
}
int main(void)
{
    (void)puts("Seyrix\n\nWelcome to Seyrix\nType 'help' for available commands.\n");
    for (;;) {
        char line[LINE], *args[ARGS]; size_t used=0, argc=0; int bad=0;
        (void)print("$ ");
        for (;;) {
            char c; int64_t n=read(0,&c,1);
            if (n!=1) { error("stdin failed.\n"); return 1; }
            if (c=='\n') { break; }
            if (used==sizeof(line)-1) { bad=1; } else { line[used++]=c; }
        }
        if (bad) { error("Line too long.\n"); continue; }
        line[used]=0; char *p=line;
        while (*p) {
            while (*p==' ' || *p=='\t' || *p=='\r') { ++p; }
            if (!*p) { break; }
            if (argc==ARGS) { bad=1; break; }
            args[argc++]=p;
            while (*p && *p!=' ' && *p!='\t' && *p!='\r') { ++p; }
            if (*p) { *p++=0; }
        }
        if (bad) { error("Too many arguments.\n"); continue; }
        if (!argc) { continue; }
        if (!strcmp(args[0],"exit")) { return 0; }
        if (!strcmp(args[0],"help")) { (void)puts("help clear echo pwd ls cat info stat checksum mount umount exit; hello filetest; storage [readtest|ahci]\nfsformat device; fsmount device; fssync; create /file; mkdir /dir; rm /path; put /file text; truncate /file bytes\nreboot [--firmware]; shutdown; poweroff; power status\nconsolebench consolehistory (no disk I/O); PgUp/PgDn Shift+Up/Down Home/End scrollback"); }
        else if (!strcmp(args[0],"reboot")) { if(argc==1)(void)power(1);else if(argc==2&&!strcmp(args[1],"--firmware"))(void)power(3);else error("Usage: reboot [--firmware]\n"); }
        else if (!strcmp(args[0],"shutdown")||!strcmp(args[0],"poweroff")) { if(argc==1)(void)power(2);else error("Usage: shutdown\n"); }
        else if (!strcmp(args[0],"power")) { if(argc==2&&!strcmp(args[1],"status"))(void)power(0);else error("Usage: power status\n"); }
        else if (!strcmp(args[0],"mount")) {
            if (argc!=3) { error("Usage: mount device /\n"); }
            else { int64_t r=mount(args[1],args[2]); if (r) { (void)print("Mount failed: "); print_integer(r); (void)putchar('\n'); } else { (void)puts("Mounted FAT32 read-only."); } }
        }
        else if (!strcmp(args[0],"umount")) { if (unmount()) { error("Unmount failed.\n"); } else { (void)puts("Initramfs root restored."); } }
        else if (!strcmp(args[0],"fsformat") || !strcmp(args[0],"fsmount")) {
            if (argc!=2) { error("Usage: fsformat device; fsmount device\n"); }
            else { fs_result(fs_control(!strcmp(args[0],"fsformat") ? 1u : 2u,args[1])); }
        }
        else if (!strcmp(args[0],"fssync")) { fs_result(fs_control(3,0)); }
        else if (!strcmp(args[0],"create") || !strcmp(args[0],"mkdir") || !strcmp(args[0],"rm")) {
            if (argc!=2) { error("Usage: create /file; mkdir /dir; rm /path\n"); }
            else { fs_result(!strcmp(args[0],"create") ? create(args[1]) : !strcmp(args[0],"mkdir") ? mkdir(args[1]) : remove_file(args[1])); }
        }
        else if (!strcmp(args[0],"truncate")) {
            uint64_t size=0; bool valid=argc==3 && args[2][0];
            if (valid) { for (const char *digit=args[2];*digit;++digit) { if (*digit<'0' || *digit>'9' || size>(UINT64_MAX-(unsigned int)(*digit-'0'))/10) { valid=false; break; } size=size*10+(unsigned int)(*digit-'0'); } }
            if (!valid) { error("Usage: truncate /file bytes\n"); } else { fs_result(truncate_file(args[1],size)); }
        }
        else if (!strcmp(args[0],"put")) {
            if (argc!=3) { error("Usage: put /file text-without-spaces\n"); }
            else { int64_t fd=open_write(args[1]); if (fd<0) { fs_result(fd); } else { fs_result(write(fd,args[2],strlen(args[2]))); (void)close(fd); } }
        }
        else if (!strcmp(args[0],"checksum")) { if (argc==2) { checksum(args[1]); } else { error("Usage: checksum /file\n"); } }
        else if (!strcmp(args[0],"storage")) {
            if (argc==1) { (void)storage_info(); }
            else if (argc==2 && !strcmp(args[1],"readtest")) { (void)storage_readtest(); }
            else if (argc==2 && !strcmp(args[1],"ahci")) { (void)storage_ahci(); }
            else { (void)puts("Usage: storage [readtest|ahci]"); }
        }
        else if (!strcmp(args[0],"consolebench")) { (void)seyrix_syscall6(SEYRIX_SYS_CONSOLE_BENCH,0,0,0,0,0,0); }
        else if (!strcmp(args[0],"consolehistory")) { for (unsigned int i=0;i<2100;++i) { char b[96]; for (unsigned int j=0;j<sizeof(b)-1;++j) { b[j]=(char)('a'+(i+j)%26); } b[95]='\n'; print_integer(i); (void)print(" "); (void)write(1,b,sizeof(b)); } }
        else if (!strcmp(args[0],"clear")) { (void)clear(); }
        else if (!strcmp(args[0],"pwd")) { (void)puts("/"); }
        else if (!strcmp(args[0],"echo")) {
            for (size_t i=1;i<argc;++i) { if (i>1) { (void)putchar(' '); } (void)print(args[i]); }
            (void)putchar('\n');
        } else if (!strcmp(args[0],"ls")) { list(argc>1 ? args[1] : "/",0); }
        else if (!strcmp(args[0],"info") || !strcmp(args[0],"stat")) { info(argc>1 ? args[1] : "/"); }
        else if (!strcmp(args[0],"cat")) { if (argc<2) { error("Usage: cat /path\n"); } else { for (size_t i=1;i<argc;++i) { cat(args[i]); } } }
        else {
            char path[128]; const char *name=args[0]; size_t n=strlen(name);
            if (name[0]=='/') { if (n>=sizeof(path)) { error("Path too long.\n"); continue; } memcpy(path,name,n+1); }
            else { if (n+5>=sizeof(path)) { error("Path too long.\n"); continue; } memcpy(path,"/bin/",5); memcpy(path+5,name,n+1); }
            int64_t pid=spawn_args(path,(unsigned int)argc,(const char *const *)args);
            if (pid<0) { error("Unknown command or executable unavailable.\n"); (void)print("Launch error: "); print_integer(pid); (void)putchar('\n'); continue; }
            int64_t status=wait(pid);
            if (status) { (void)print("Child status: "); print_integer(status); (void)putchar('\n'); }
        }
    }
}
