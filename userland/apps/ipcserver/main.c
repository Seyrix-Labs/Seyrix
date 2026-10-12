#include "../ipc_test.h"
static void decimal(uint64_t n,char *out)
{
    char digits[24];unsigned int count=0;do {digits[count++]=(char)('0'+n%10);n/=10;} while(n);
    for(unsigned int i=0;i<count;++i) {out[i]=digits[count-1-i];}out[count]=0;
}
static void baseline(void)
{
    struct ipc_stats s;CHECK(ipc_get_stats(&s)==0);
    CHECK(!s.endpoints && !s.handles && !s.messages && !s.waiters);
}
static void wait_block(bool sending,uint64_t before)
{
    for(unsigned int i=0;i<10000000;++i) {
        struct ipc_stats s;CHECK(ipc_get_stats(&s)==0);
        if((sending ? s.send_blocks : s.receive_blocks)>before && s.waiters) {return;}
    }
    CHECK(0);
}
static void scenario(const char *mode)
{
    struct ipc_pair pair;CHECK(ipc_pair_create(&pair)==0);
    struct ipc_stats before;CHECK(ipc_get_stats(&before)==0);
    const char *args[]={"ipcclient",mode};
    int64_t pid=spawn_ipc("/bin/ipcclient",2,args,pair.side[1]);CHECK(pid>0);
    CHECK(ipc_close(pair.side[1])==-SEYRIX_ERR_BADF);
    struct ipc_message m;
    bool send=!strcmp(mode,"sendblock") || !strcmp(mode,"sendclose");
    if(send || !strcmp(mode,"receiveblock") || !strcmp(mode,"receiveclose") || !strcmp(mode,"orphan")) {
        wait_block(send,send ? before.send_blocks : before.receive_blocks);
    }
    if(!strcmp(mode,"orphan")) {__asm__ volatile("ud2");}
    if(!strcmp(mode,"sendblock")) {
        for(unsigned int i=0;i<=IPC_DEPTH;++i) {CHECK(ipc_receive(pair.side[0],&m,0)==0);ipc_test_verify(&m,i);}
    } else if(!strcmp(mode,"receiveblock")) {m=ipc_test_message(77);CHECK(ipc_send(pair.side[0],&m,0)==0);}
    else if(!strcmp(mode,"sendclose") || !strcmp(mode,"receiveclose")) {CHECK(ipc_close(pair.side[0])==0);}
    else if(!strcmp(mode,"fault")) {
        CHECK(ipc_receive(pair.side[0],&m,0)==0);ipc_test_verify(&m,1);
        CHECK(ipc_receive(pair.side[0],&m,0)==-SEYRIX_ERR_PIPE);
    } else if(!strcmp(mode,"exchange")) {
        for(unsigned int i=0;i<128;++i) {
            m=ipc_test_message(i);CHECK(ipc_send(pair.side[0],&m,0)==0);
            CHECK(ipc_receive(pair.side[0],&m,0)==0);ipc_test_verify(&m,i);
        }
        CHECK(ipc_receive(pair.side[0],&m,0)==0);CHECK(m.length==0);
        for(unsigned int i=0;i<IPC_PAYLOAD;++i) {CHECK(m.data[i]==0);}
    }
    CHECK(wait(pid)==(!strcmp(mode,"fault") ? 134 : 0));
    if(strcmp(mode,"sendclose") && strcmp(mode,"receiveclose")) {CHECK(ipc_close(pair.side[0])==0);}
    baseline();
}
int main(int argc,char **argv)
{
    CHECK(ipc_inherited()==-SEYRIX_ERR_BADF);baseline();
    if(argc>1 && !strcmp(argv[1],"fault")) {scenario("orphan");return 98;}
    struct ipc_pair pair;CHECK(ipc_pair_create(&pair)==0);
    struct ipc_message m=ipc_test_message(1);
    CHECK(ipc_send(pair.side[0],&m,2)==-SEYRIX_ERR_INVAL);
    CHECK(ipc_send(pair.side[0],(void *)SEYRIX_USER_END,0)==-SEYRIX_ERR_FAULT);
    CHECK(ipc_send(pair.side[0],(void *)(SEYRIX_USER_END-16),0)==-SEYRIX_ERR_FAULT);
    m.length=IPC_PAYLOAD+1;CHECK(ipc_send(pair.side[0],&m,0)==-SEYRIX_ERR_INVAL);m.length=IPC_PAYLOAD;
    m.version=2;CHECK(ipc_send(pair.side[0],&m,0)==-SEYRIX_ERR_INVAL);m.version=IPC_VERSION;
    m.reserved=1;CHECK(ipc_send(pair.side[0],&m,0)==-SEYRIX_ERR_INVAL);m.reserved=0;
    CHECK(ipc_receive(pair.side[1],&m,IPC_NONBLOCK)==-SEYRIX_ERR_AGAIN);
    CHECK(ipc_send(pair.side[0],&m,0)==0);
    CHECK(ipc_receive(pair.side[1],(void *)&main,0)==-SEYRIX_ERR_FAULT);
    CHECK(ipc_receive(pair.side[1],&m,0)==0);ipc_test_verify(&m,1);
    const char *bad[]={"ipcclient","exchange"};
    CHECK(spawn_ipc("/bin/absent",2,bad,pair.side[1])==-SEYRIX_ERR_NOENT);
    for(unsigned int i=0;i<20;++i) {CHECK(spawn_ipc("/bin/ipcbad",2,bad,pair.side[1])==-SEYRIX_ERR_NOEXEC);}
    CHECK(spawn_ipc("/bin/ipcclient",SEYRIX_ARG_MAX+1,bad,pair.side[1])==-SEYRIX_ERR_2BIG);
    CHECK(spawn_ipc("/bin/ipcclient",1,(void *)SEYRIX_USER_END,pair.side[1])==-SEYRIX_ERR_FAULT);
    CHECK(spawn_ipc("/bin/sh",0,0,UINT64_MAX)==-SEYRIX_ERR_BADF);
    /* Deliberately disclose the exact live token in argv. Knowledge conveys no authority. */
    char token[24];decimal(pair.side[0],token);const char *foreign[]={"ipcclient","untrusted",token};
    int64_t pid=spawn_args("/bin/ipcclient",3,foreign);CHECK(pid>0 && wait(pid)==0);
    uint64_t stale=pair.side[0];CHECK(ipc_close(pair.side[0])==0);CHECK(ipc_close(pair.side[1])==0);
    CHECK(ipc_pair_create(&pair)==0);CHECK(ipc_close(stale)==-SEYRIX_ERR_BADF);
    CHECK(ipc_close(pair.side[0])==0);CHECK(ipc_close(pair.side[1])==0);
    struct ipc_pair all[IPC_HANDLES/2];
    for(unsigned int i=0;i<IPC_HANDLES/2;++i) {CHECK(ipc_pair_create(&all[i])==0);}
    CHECK(ipc_pair_create(&pair)==-SEYRIX_ERR_MFILE);
    for(unsigned int i=0;i<IPC_HANDLES/2;++i) {CHECK(ipc_close(all[i].side[0])==0 && ipc_close(all[i].side[1])==0);}
    baseline();(void)puts("Phase8G Ring3 security, usercopy, failed spawn rollback and handle limits PASS");
    scenario("sendblock");scenario("receiveblock");scenario("sendclose");scenario("receiveclose");scenario("fault");
    (void)puts("Phase8G Ring3 blocking send/receive, close and peer fault PASS");
    for(unsigned int i=0;i<20;++i) {scenario("exchange");}
    (void)puts("Phase8G Ring3 2560 full-duplex round trips and 20 cleanup cycles PASS");
    return 0;
}
