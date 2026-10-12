#include <seyrix/snapshotfs.h>
static struct sx_volume volume;
static unsigned char cached[SX_SECTORS*512u],durable[SX_SECTORS*512u];
static unsigned int events,reads,fail_event,kind,fail_read;
static size_t transferred;
static unsigned int result_node;
static void copy(void *d,const void *s,size_t n) { unsigned char *a=d; const unsigned char *b=s; for(size_t i=0;i<n;++i) { a[i]=b[i]; } }
static int read_disk(void *c,uint32_t l,uint32_t n,void *b)
{ (void)c; if(++reads==fail_read || l>=SX_SECTORS || n>SX_SECTORS-l) { return 1; } copy(b,cached+(size_t)l*512,(size_t)n*512); return 0; }
static int write_disk(void *c,uint32_t l,uint32_t n,const void *b)
{
    (void)c; if(l>=SX_SECTORS || n>SX_SECTORS-l) { return 1; }
    bool fail=++events==fail_event; size_t size=(size_t)n*512;
    if(!fail || kind==2) { copy(cached+(size_t)l*512,b,size); }
    if(fail && kind==3) { copy(cached+(size_t)l*512,b,size/2); copy(durable+(size_t)l*512,b,size/2); }
    return fail;
}
static int flush_disk(void *c)
{
    (void)c; bool fail=++events==fail_event;
    if(!fail || kind==2) { copy(durable,cached,sizeof(cached)); }
    if(fail && kind==3) { copy(durable,cached,sizeof(cached)/2); }
    return fail;
}
__declspec(dllexport) void sx2_restart(void)
{
    copy(cached,durable,sizeof(cached)); events=0; reads=0; fail_event=0; fail_read=0;
    struct sx_backend b={.fixture_authorized=true,.sectors=SX_SECTORS,.read=read_disk,.write=write_disk,.flush=flush_disk}; sx_init(&volume,&b);
}
__declspec(dllexport) unsigned char *sx2_disk(void) { return durable; }
__declspec(dllexport) void sx2_fault(unsigned int event,unsigned int mode) { events=0; fail_event=event; kind=mode; }
__declspec(dllexport) unsigned int sx2_events(void) { return events; }
__declspec(dllexport) unsigned int sx2_reads(void) { return reads; }
__declspec(dllexport) void sx2_fail_read(unsigned int event) { reads=0; fail_read=event; }
__declspec(dllexport) unsigned int sx2_node(void) { return result_node; }
__declspec(dllexport) size_t sx2_transferred(void) { return transferred; }
__declspec(dllexport) int sx2_call(unsigned int op,unsigned int node,unsigned int parent,const char *name,void *buffer,size_t offset,size_t size)
{
    struct sx_request r={.op=(enum sx_op)op,.node=node,.parent=parent,.name=name,.buffer=buffer,.offset=offset,.size=size};
    int result=sx_exec(&volume,&r); result_node=r.node; transferred=r.transferred; return result;
}
__declspec(dllexport) int sx2_denied(void)
{
    volume.backend.fixture_authorized=false; struct sx_request r={.op=SX_FORMAT}; int result=sx_exec(&volume,&r);
    volume.backend.fixture_authorized=true; return result;
}
