#include "../ipc_test.h"
static void debug(const char *text)
{ (void)seyrix_syscall6(SEYRIX_SYS_WRITE_DEBUG,(uint64_t)text,strlen(text),0,0,0,0); }
static void wait_for_combined_waiter(void)
{
    for(;;) {
        struct ipc_stats stats; CHECK(ipc_get_stats(&stats)==0);
        if(stats.waiters) { return; }
    }
}
int main(int argc,char **argv)
{
    CHECK(argv[argc]==0);
    if(argc==1 || (argc>1 && !strcmp(argv[1],"untrusted"))) {
        CHECK(ipc_inherited()==-SEYRIX_ERR_BADF);
        uint64_t guessed=1;
        if(argc>2) {guessed=0;for(const char *c=argv[2];*c;++c) {guessed=guessed*10+(unsigned int)(*c-'0');}}
        struct ipc_message m=ipc_test_message(1);
        CHECK(ipc_send(guessed,&m,IPC_NONBLOCK)==-SEYRIX_ERR_BADF);
        CHECK(ipc_receive(guessed,&m,IPC_NONBLOCK)==-SEYRIX_ERR_BADF);
        CHECK(ipc_close(guessed)==-SEYRIX_ERR_BADF);
        CHECK(spawn_ipc("/bin/ipcclient",0,0,guessed)==-SEYRIX_ERR_BADF);
        (void)puts("Phase8G ordinary spawn and foreign handle denied");return 0;
    }
    int64_t inherited=ipc_inherited();CHECK(inherited>0);uint64_t h=(uint64_t)inherited;
    struct ipc_message m=ipc_test_message(1);
    if(!strcmp(argv[1],"waitany")) {
        wait_for_combined_waiter();
        debug("Phase8F combined wait registered");
        CHECK(ipc_receive(h,&m,0)==0 && m.type==0x81);
        wait_for_combined_waiter();
        debug("Phase8F combined IPC wait registered");
        m=ipc_test_message(0x82);CHECK(ipc_send(h,&m,0)==0);
        CHECK(ipc_close(h)==0);
        return 0;
    }
    if(!strcmp(argv[1],"sendblock") || !strcmp(argv[1],"sendclose")) {
        for(unsigned int i=0;i<IPC_DEPTH;++i) {m=ipc_test_message(i);CHECK(ipc_send(h,&m,IPC_NONBLOCK)==0);}
        m=ipc_test_message(IPC_DEPTH);int64_t r=ipc_send(h,&m,0);
        CHECK(r==(!strcmp(argv[1],"sendclose") ? -SEYRIX_ERR_PIPE : 0));
    } else if(!strcmp(argv[1],"receiveblock") || !strcmp(argv[1],"receiveclose") || !strcmp(argv[1],"orphan")) {
        int64_t r=ipc_receive(h,&m,0);
        if(!strcmp(argv[1],"receiveblock")) {CHECK(r==0);ipc_test_verify(&m,77);}
        else {CHECK(r==-SEYRIX_ERR_PIPE);}
        if(!strcmp(argv[1],"orphan")) {(void)puts("Phase8G orphan blocked receiver disconnected");}
    } else if(!strcmp(argv[1],"fault")) {
        CHECK(ipc_send(h,&m,0)==0);__asm__ volatile("ud2");
    } else if(!strcmp(argv[1],"exchange")) {
        for(unsigned int i=0;i<128;++i) {
            CHECK(ipc_receive(h,&m,0)==0);ipc_test_verify(&m,i);
            CHECK(ipc_send(h,&m,0)==0);
        }
        m=(struct ipc_message){.version=IPC_VERSION};CHECK(ipc_send(h,&m,0)==0);
    } else {return 98;}
    CHECK(ipc_close(h)==0);CHECK(ipc_close(h)==-SEYRIX_ERR_BADF);
    CHECK(ipc_inherited()==-SEYRIX_ERR_BADF);return 0;
}
