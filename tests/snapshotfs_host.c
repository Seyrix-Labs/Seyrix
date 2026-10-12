#include <seyrix/snapshotfs.h>
static struct sx_volume volume;
static unsigned char cache[SX_SECTORS*512];
static unsigned char *durable;
static unsigned int events,fail_event,fail_mode,reads,fail_read;
static void bytes(unsigned char *d,const unsigned char *s,size_t n)
{ for (size_t i=0;i<n;++i) { d[i]=s[i]; } }
static int read_fixture(void *c,uint32_t l,uint32_t n,void *p)
{
    (void)c; ++reads;
    if (reads==fail_read) { return 1; }
    if (l>SX_SECTORS || n>SX_SECTORS-l) { return 1; }
    bytes(p,cache+l*512,n*512); return 0;
}
static int write_fixture(void *c,uint32_t l,uint32_t n,const void *p)
{
    (void)c; ++events;
    if (l>SX_SECTORS || n>SX_SECTORS-l) { return 1; }
    if (events==fail_event) {
        if (fail_mode) { bytes(cache+l*512,p,fail_mode==1 ? n*512 : n*512/2); }
        /* A failed write can reach media before any successful flush. */
        if (fail_mode==2) { bytes(durable+l*512,p,n*512/2); }
        return 1;
    }
    bytes(cache+l*512,p,n*512); return 0;
}
static int flush_fixture(void *c)
{
    (void)c; ++events;
    if (events==fail_event) {
        if (fail_mode) { bytes(durable,cache,fail_mode==1 ? sizeof(cache) : sizeof(cache)/2); }
        return 1;
    }
    bytes(durable,cache,sizeof(cache)); return 0;
}
__declspec(dllexport) void sx_attach(void *p,int authorized)
{
    durable=p; bytes(cache,durable,sizeof(cache)); events=0; reads=0; fail_event=0; fail_read=0;
    struct sx_backend b={.fixture_authorized=authorized!=0,.sectors=SX_SECTORS,
        .read=read_fixture,.write=write_fixture,.flush=flush_fixture}; sx_init(&volume,&b);
}
__declspec(dllexport) void sx_fault(unsigned int event,unsigned int mode)
{ events=0; fail_event=event; fail_mode=mode; }
__declspec(dllexport) unsigned int sx_events(void) { return events; }
__declspec(dllexport) unsigned int sx_reads(void) { return reads; }
__declspec(dllexport) void sx_read_fault(unsigned int event) { reads=0; fail_read=event; }
__declspec(dllexport) int sx_call(unsigned int op,unsigned int node,unsigned int parent,
    const char *name,size_t offset,void *buffer,size_t size,unsigned int *out,size_t *transferred)
{
    struct sx_request r={.op=(enum sx_op)op,.node=node,.parent=parent,.name=name,
        .offset=offset,.buffer=buffer,.size=size};
    int result=sx_exec(&volume,&r); *out=r.node; *transferred=r.transferred; return result;
}
__declspec(dllexport) int sx_busy_contract(void)
{
    atomic_flag_test_and_set(&volume.busy);
    struct sx_request r={.op=SX_SYNC}; int result=sx_exec(&volume,&r);
    atomic_flag_clear(&volume.busy); return result;
}
