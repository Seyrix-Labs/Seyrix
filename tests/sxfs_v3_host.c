#include <seyrix/snapshotfs.h>
#define EXPORT __declspec(dllexport)
static struct sx_volume volume;
static unsigned char cached[SX_SECTORS*512ull],durable[SX_SECTORS*512ull];
static uint32_t dirty[64],ndirty;
static unsigned int event,fail_event,fail_kind,read_count,fail_read,metadata_writes,data_writes,flush_count;
static void copy(void *d,const void *s,size_t n) { unsigned char *a=d; const unsigned char *b=s; for(size_t i=0;i<n;++i) { a[i]=b[i]; } }
static void zero(void *p,size_t n) { unsigned char *a=p; for(size_t i=0;i<n;++i) { a[i]=0; } }
static int read_disk(void *c,uint32_t l,uint32_t n,void *b)
{ (void)c; if(++read_count==fail_read || l>=SX_SECTORS || n>SX_SECTORS-l) { return 1; } copy(b,cached+(size_t)l*512,(size_t)n*512); return 0; }
static void dirt(uint32_t l) { for(unsigned int i=0;i<ndirty;++i) { if(dirty[i]==l) { return; } } if(ndirty==64) { __builtin_trap(); } dirty[ndirty++]=l; }
static int write_disk(void *c,uint32_t l,uint32_t n,const void *b)
{
    (void)c; bool failed=++event==fail_event;
    bool meta=l<2; for(unsigned int i=0;i<volume.staged;++i) { if(volume.pages[i].sector==l) { meta=volume.pages[i].metadata; } }
    if(meta) { metadata_writes+=n; } else { data_writes+=n; }
    if(l>=SX_SECTORS || n>SX_SECTORS-l) { return 1; }
    if(failed && !fail_kind) { return 1; }
    for(unsigned int i=0;i<n;++i) { dirt(l+i); }
    copy(cached+(size_t)l*512,b,failed && fail_kind==2 ? (size_t)n*256 : (size_t)n*512);
    if(failed && fail_kind==2) { copy(durable+(size_t)l*512,b,(size_t)n*256); }
    return failed;
}
static int flush_disk(void *c)
{
    (void)c; ++flush_count; bool failed=++event==fail_event;
    if(failed && !fail_kind) { return 1; }
    unsigned int count=failed && fail_kind==2 ? (ndirty+1)/2 : ndirty;
    for(unsigned int i=0;i<count;++i) { copy(durable+(size_t)dirty[i]*512,cached+(size_t)dirty[i]*512,512); }
    if(!failed) { ndirty=0; } return failed;
}
EXPORT void sx3_counts(void) { event=0; metadata_writes=0; data_writes=0; flush_count=0; read_count=0; fail_event=0; fail_read=0; }
EXPORT void sx3_restart(void)
{ copy(cached,durable,sizeof(cached)); ndirty=0; sx3_counts(); struct sx_backend b={0,true,SX_SECTORS,read_disk,write_disk,flush_disk}; sx_init(&volume,&b); }
EXPORT void sx3_fresh(void) { zero(durable,sizeof(durable)); sx3_restart(); }
EXPORT unsigned char *sx3_disk(void) { return durable; }
EXPORT unsigned char *sx3_cached(void) { return cached; }
EXPORT unsigned int sx3_events(void) { return event; }
EXPORT unsigned int sx3_metadata(void) { return metadata_writes; }
EXPORT unsigned int sx3_data(void) { return data_writes; }
EXPORT unsigned int sx3_flushes(void) { return flush_count; }
EXPORT unsigned int sx3_reads(void) { return read_count; }
EXPORT size_t sx3_memory(void) { return sizeof(volume); }
EXPORT void sx3_fault(unsigned int e,unsigned int k) { sx3_counts(); fail_event=e; fail_kind=k; }
EXPORT void sx3_read_fault(unsigned int e) { sx3_counts(); fail_read=e; }
static struct sx_request request;
EXPORT int sx3_call(unsigned int op,unsigned int node,unsigned int parent,const char *name,void *buffer,size_t offset,size_t size)
{ request=(struct sx_request){.op=(enum sx_op)op,.node=node,.parent=parent,.name=name,.buffer=buffer,.offset=offset,.size=size}; return sx_exec(&volume,&request); }
EXPORT unsigned int sx3_node(void) { return request.node; }
EXPORT size_t sx3_transferred(void) { return request.transferred; }
EXPORT void sx3_generation(uint64_t n) { volume.generation=n; }
