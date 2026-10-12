#include <seyrix/snapshotfs.h>
/* The ordinary build excludes this core; only fixtures and the isolated
 * Phase8A kernel can compile it. The kernel adapter owns the virtual grant. */
#if !defined(SEYRIX_FS_FIXTURE) && !defined(SEYRIX_PHASE8A)
#error snapshotfs is restricted to explicitly authorized fixtures or Phase8A
#endif
static void copy(unsigned char *d,const unsigned char *s,size_t n)
{ for (size_t i=0;i<n;++i) { d[i]=s[i]; } }
static void zero(unsigned char *d,size_t n)
{ for (size_t i=0;i<n;++i) { d[i]=0; } }
static bool empty(const unsigned char *p,size_t n)
{ for (size_t i=0;i<n;++i) { if (p[i]) { return false; } } return true; }
static bool equal(const unsigned char *a,const unsigned char *b,size_t n)
{ for (size_t i=0;i<n;++i) { if (a[i]!=b[i]) { return false; } } return true; }
static uint64_t get(const unsigned char *p,unsigned int n)
{ uint64_t v=0; for (unsigned int i=0;i<n;++i) { v|=(uint64_t)p[i]<<(8*i); } return v; }
static void put(unsigned char *p,uint64_t v,unsigned int n)
{ for (unsigned int i=0;i<n;++i) { p[i]=(unsigned char)(v>>(8*i)); } }
static uint32_t hash(const unsigned char *p,size_t n)
{ uint32_t h=2166136261u; for (size_t i=0;i<n;++i) { h=(h^p[i])*16777619u; } return h; }
static unsigned char *entry(unsigned char *p,unsigned int i) { return p+i*64; }
static unsigned char *data(unsigned char *p,unsigned int i) { return p+1024+i*512; }
static bool name_ok(const unsigned char *n)
{
    unsigned int len=0;
    while (len<32 && n[len]) {
        if (n[len]<33 || n[len]>126 || n[len]=='/' || n[len]=='\\' || n[len]==':') { return false; }
        ++len;
    }
    return len && len<32 && !(len==1 && n[0]=='.') &&
        !(len==2 && n[0]=='.' && n[1]=='.') && empty(n+len,32-len);
}
static int validate(unsigned char *p)
{
    if (p[0]!=2 || !empty(p+1,63) || !empty(data(p,0),512)) { return SX_CORRUPT; }
    for (unsigned int i=1;i<SX_NODES;++i) {
        unsigned char *e=entry(p,i); unsigned int size=(unsigned int)get(e+34,2);
        if (!e[0]) {
            if (!empty(e,64) || !empty(data(p,i),512)) { return SX_CORRUPT; }
            continue;
        }
        if (e[0]>2 || e[1]>=SX_NODES || entry(p,e[1])[0]!=2 ||
            !name_ok(e+2) || !empty(e+36,28) || size>512 || (e[0]==2 && size) ||
            !empty(data(p,i)+size,512-size)) { return SX_CORRUPT; }
        unsigned int parent=i,steps=0;
        while (parent) {
            if (++steps>=SX_NODES) { return SX_CORRUPT; }
            parent=entry(p,parent)[1];
            if (parent>=SX_NODES || entry(p,parent)[0]!=2) { return SX_CORRUPT; }
        }
        for (unsigned int j=1;j<i;++j) {
            unsigned char *other=entry(p,j);
            if (other[0] && e[1]==other[1] && equal(e+2,other+2,32)) { return SX_CORRUPT; }
        }
    }
    return SX_OK;
}
void sx_init(struct sx_volume *v,const struct sx_backend *b)
{
    v->backend=*b; v->busy=(atomic_flag)ATOMIC_FLAG_INIT;
    v->mounted=false; v->poisoned=false; v->bank=0; v->generation=0;
    zero(v->image,SX_PAYLOAD); zero(v->work,SX_PAYLOAD); zero(v->header,512);
}
static int failure(struct sx_volume *v) { v->poisoned=true; return SX_IO; }
static void header(struct sx_volume *v,uint64_t generation)
{
    zero(v->header,512); copy(v->header,(const unsigned char *)"SXFS8A01",8);
    put(v->header+8,1,4); put(v->header+12,hash(v->work,SX_PAYLOAD),4);
    put(v->header+16,generation,8); put(v->header+24,hash(v->header,512),4);
}
/* Invalidate inactive bank durably before changing its payload. Every failed
 * write/flush poisons the session. No automatic replay, rollback or repair. */
static int publish(struct sx_volume *v,unsigned int bank,uint64_t generation)
{
    struct sx_backend *b=&v->backend; zero(v->header,512);
    if (b->write(b->context,bank*19,1,v->header) || b->flush(b->context) ||
        b->write(b->context,bank*19+1,18,v->work) || b->flush(b->context)) { return failure(v); }
    header(v,generation);
    if (b->write(b->context,bank*19,1,v->header) || b->flush(b->context)) { return failure(v); }
    return SX_OK;
}
static int load(struct sx_volume *v,unsigned int bank,unsigned char *p,uint64_t *generation)
{
    struct sx_backend *b=&v->backend;
    if (b->read(b->context,bank*19,1,v->header) || b->read(b->context,bank*19+1,18,p)) { return failure(v); }
    uint32_t checksum=(uint32_t)get(v->header+24,4); put(v->header+24,0,4);
    if (!equal(v->header,(const unsigned char *)"SXFS8A01",8) || get(v->header+8,4)!=1 ||
        !empty(v->header+28,484) || checksum!=hash(v->header,512) ||
        get(v->header+12,4)!=hash(p,SX_PAYLOAD) || !get(v->header+16,8)) { return SX_CORRUPT; }
    *generation=get(v->header+16,8); return validate(p);
}
static int execute(struct sx_volume *v,struct sx_request *r)
{
    struct sx_backend *b=&v->backend; r->transferred=0;
    if (!b->fixture_authorized) { return SX_DENIED; }
    if (b->sectors!=SX_SECTORS || !b->read || !b->write || !b->flush) { return SX_UNSUPPORTED; }
    if (v->poisoned) { return SX_IO; }
    if (r->op==SX_FORMAT) {
        if (v->mounted) { return SX_BUSY; }
        zero(v->work,SX_PAYLOAD); v->work[0]=2;
        int result=publish(v,0,1); if (result) { return result; }
        return publish(v,1,1);
    }
    if (r->op==SX_MOUNT) {
        if (v->mounted) { return SX_BUSY; }
        uint64_t a=0,c=0; int result=load(v,0,v->image,&a);
        if (result) { return result; } result=load(v,1,v->work,&c); if (result) { return result; }
        if ((a==c && (a!=1 || !equal(v->image,v->work,SX_PAYLOAD))) ||
            !(a&1) || (c!=1 && (c&1)) ||
            (a>c && a-c!=1) || (c>a && c-a!=1)) { return SX_CORRUPT; }
        v->bank=c>a ? 1 : 0; v->generation=c>a ? c : a;
        if (c>a) { copy(v->image,v->work,SX_PAYLOAD); } v->mounted=true; return SX_OK;
    }
    if (!v->mounted) { return SX_INVALID; }
    if (r->op==SX_SYNC || r->op==SX_UNMOUNT) {
        if (b->flush(b->context)) { return failure(v); }
        if (r->op==SX_UNMOUNT) { v->mounted=false; } return SX_OK;
    }
    copy(v->work,v->image,SX_PAYLOAD);
    unsigned char *e=0,*bytes=0;
    if (r->op==SX_CREATE || r->op==SX_MKDIR || r->op==SX_LOOKUP) {
        unsigned char name[32]={0};
        if (!r->name || r->parent>=SX_NODES || entry(v->work,r->parent)[0]!=2) { return SX_INVALID; }
        unsigned int length=0; while (length<32 && r->name[length]) { name[length]=(unsigned char)r->name[length]; ++length; }
        if (!name_ok(name)) { return SX_INVALID; }
        unsigned int free_node=0;
        for (unsigned int i=1;i<SX_NODES;++i) {
            e=entry(v->work,i);
            if (!e[0]) { if (!free_node) { free_node=i; } continue; }
            if (e[1]==r->parent && equal(e+2,name,32)) {
                if (r->op!=SX_LOOKUP) { return SX_EXISTS; } r->node=i; return SX_OK;
            }
        }
        if (r->op==SX_LOOKUP) { return SX_NOENT; }
        if (!free_node) { return SX_FULL; }
        r->node=free_node; e=entry(v->work,free_node); e[0]=r->op==SX_CREATE ? 1 : 2;
        e[1]=(unsigned char)r->parent; copy(e+2,name,32);
    } else {
        if (!r->node || r->node>=SX_NODES || !entry(v->work,r->node)[0]) { return SX_NOENT; }
        e=entry(v->work,r->node); bytes=data(v->work,r->node);
        size_t size=(size_t)get(e+34,2);
        if (r->op==SX_REMOVE) {
            for (unsigned int i=1;i<SX_NODES;++i) {
                if (entry(v->work,i)[0] && entry(v->work,i)[1]==r->node) { return SX_BUSY; }
            }
            zero(e,64); zero(bytes,512);
        } else {
            if (e[0]!=1) { return SX_UNSUPPORTED; }
            if (r->op==SX_READ) {
                if (r->size && !r->buffer) { return SX_INVALID; }
                size_t count=r->offset>=size ? 0 : size-r->offset; if (count>r->size) { count=r->size; }
                if (count) { copy(r->buffer,bytes+r->offset,count); } r->transferred=count; return SX_OK;
            }
            if (r->op==SX_WRITE) {
                if (r->offset>512 || r->size>512-r->offset) { return SX_FULL; }
                if (r->size && !r->buffer) { return SX_INVALID; }
                if (!r->size) { return SX_OK; }
                copy(bytes+r->offset,r->buffer,r->size);
                if (r->offset+r->size>size) { put(e+34,r->offset+r->size,2); }
            } else if (r->op==SX_TRUNCATE) {
                if (r->size>512) { return SX_FULL; }
                if (r->size<size) { zero(bytes+r->size,512-r->size); } put(e+34,r->size,2);
            } else { return SX_UNSUPPORTED; }
        }
    }
    if (v->generation==UINT64_MAX) { return SX_FULL; }
    int result=validate(v->work); if (result) { return result; }
    result=publish(v,1-v->bank,v->generation+1); if (result) { return result; }
    copy(v->image,v->work,SX_PAYLOAD); v->bank=1-v->bank; ++v->generation;
    if (r->op==SX_WRITE) { r->transferred=r->size; } return SX_OK;
}
int sx_exec(struct sx_volume *v,struct sx_request *r)
{
    if (!v || !r) { return SX_INVALID; }
    if (atomic_flag_test_and_set_explicit(&v->busy,memory_order_acquire)) { return SX_BUSY; }
    int result=execute(v,r); atomic_flag_clear_explicit(&v->busy,memory_order_release); return result;
}
