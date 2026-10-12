#include <seyrix/snapshotfs.h>
#ifndef SEYRIX_PHASE8B
#error snapshotfs v2 is restricted to the isolated Phase8B build
#endif
#define LINKS (SX_NODES*64u)
#define SUMS (LINKS+SX_SECTORS*2u)
#define END 65535u
#define META 65534u
static void copy(void *d,const void *s,size_t n)
{ unsigned char *a=d; const unsigned char *b=s; for(size_t i=0;i<n;++i) { a[i]=b[i]; } }
static void zero(void *d,size_t n)
{ unsigned char *a=d; for(size_t i=0;i<n;++i) { a[i]=0; } }
static bool empty(const unsigned char *p,size_t n)
{ for(size_t i=0;i<n;++i) { if(p[i]) { return false; } } return true; }
static bool equal(const unsigned char *a,const unsigned char *b,size_t n)
{ for(size_t i=0;i<n;++i) { if(a[i]!=b[i]) { return false; } } return true; }
static uint64_t get(const unsigned char *p,unsigned int n)
{ uint64_t x=0; for(unsigned int i=0;i<n;++i) { x|=(uint64_t)p[i]<<(8*i); } return x; }
static void put(unsigned char *p,uint64_t x,unsigned int n)
{ for(unsigned int i=0;i<n;++i) { p[i]=(unsigned char)(x>>(8*i)); } }
static uint32_t hash(const unsigned char *p,size_t n)
{ uint32_t h=2166136261u; for(size_t i=0;i<n;++i) { h=(h^p[i])*16777619u; } return h; }
static unsigned char *entry(unsigned char *p,unsigned int i) { return p+i*64u; }
static unsigned int link(const unsigned char *p,unsigned int i) { return (unsigned int)get(p+LINKS+i*2u,2); }
static void setlink(unsigned char *p,unsigned int i,unsigned int x) { put(p+LINKS+i*2u,x,2); }
static uint32_t sum(const unsigned char *p,unsigned int i) { return (uint32_t)get(p+SUMS+i*4u,4); }
static void setsum(unsigned char *p,unsigned int i,uint32_t x) { put(p+SUMS+i*4u,x,4); }
static bool marked(const unsigned char *p,unsigned int i) { return (p[i/8]&(1u<<(i%8)))!=0; }
static void mark(unsigned char *p,unsigned int i) { p[i/8]|=(unsigned char)(1u<<(i%8)); }
static bool name_ok(const unsigned char *p)
{
    unsigned int n=0; while(n<32 && p[n]) {
        if(p[n]<33 || p[n]>126 || p[n]=='/' || p[n]=='\\' || p[n]==':') { return false; } ++n;
    }
    return n && n<32 && !(n==1 && p[0]=='.') && !(n==2 && p[0]=='.' && p[1]=='.') && empty(p+n,32-n);
}
static int failure(struct sx_volume *v) { v->poisoned=true; return SX_IO; }
static int read_sector(struct sx_volume *v,const unsigned char *p,unsigned int i)
{
    if(v->backend.read(v->backend.context,i,1,v->sector)) { return failure(v); }
    return hash(v->sector,512)==sum(p,i) ? SX_OK : SX_CORRUPT;
}
/* Reconstruct ownership rather than trusting the disk allocation table. */
static int validate(struct sx_volume *v,unsigned char *p,bool disk)
{
    if(p[0]!=2 || !empty(p+1,63)) { return SX_CORRUPT; }
    zero(v->seen,sizeof(v->seen));
    for(unsigned int i=0;i<SX_DATA_START;++i) {
        if(link(p,i)!=META || sum(p,i)) { return SX_CORRUPT; }
    }
    for(unsigned int i=1;i<SX_NODES;++i) {
        unsigned char *e=entry(p,i); unsigned int size=(unsigned int)sx_size(e),count=(unsigned int)get(e+42,2),first=(unsigned int)get(e+40,2);
        if(!e[0]) { if(!empty(e,64)) { return SX_CORRUPT; } continue; }
        if(e[0]>2 || e[1] || sx_parent(e)>=SX_NODES || entry(p,sx_parent(e))[0]!=2 ||
           !name_ok(sx_name(e)) || !empty(e+44,20) || size>SX_MAX_FILE ||
           count!=(size+511u)/512u || (!count && first) || (e[0]==2 && size)) { return SX_CORRUPT; }
        unsigned int parent=i,steps=0;
        while(parent) {
            if(++steps>=SX_NODES) { return SX_CORRUPT; }
            parent=sx_parent(entry(p,parent));
            if(parent>=SX_NODES || entry(p,parent)[0]!=2) { return SX_CORRUPT; }
        }
        for(unsigned int j=1;j<i;++j) {
            unsigned char *other=entry(p,j);
            if(other[0] && sx_parent(e)==sx_parent(other) && equal(sx_name(e),sx_name(other),32)) { return SX_CORRUPT; }
        }
        unsigned int block=first;
        for(unsigned int k=0;k<count;++k) {
            if(block<SX_DATA_START || block>=SX_SECTORS || marked(v->seen,block)) { return SX_CORRUPT; }
            mark(v->seen,block);
            if(disk) {
                int r=read_sector(v,p,block); if(r) { return r; }
                if(k+1==count && size%512 && !empty(v->sector+size%512,512-size%512)) { return SX_CORRUPT; }
            }
            block=link(p,block);
        }
        if(count && block!=END) { return SX_CORRUPT; }
    }
    for(unsigned int i=SX_DATA_START;i<SX_SECTORS;++i) {
        if(marked(v->seen,i)) { if(!link(p,i) || link(p,i)==META) { return SX_CORRUPT; } }
        else if(link(p,i) || sum(p,i)) { return SX_CORRUPT; }
    }
    return SX_OK;
}
void sx_init(struct sx_volume *v,const struct sx_backend *b)
{
    v->backend=*b; v->busy=(atomic_flag)ATOMIC_FLAG_INIT; v->mounted=false; v->poisoned=false;
    v->bank=0; v->generation=0; zero(v->image,SX_PAYLOAD); zero(v->work,SX_PAYLOAD);
}
static int begin(struct sx_volume *v,unsigned int bank)
{
    zero(v->header,512);
    if(v->backend.write(v->backend.context,bank*SX_BANK_SECTORS,1,v->header) || v->backend.flush(v->backend.context)) { return failure(v); }
    return SX_OK;
}
static int finish(struct sx_volume *v,unsigned int bank,uint64_t generation)
{
    struct sx_backend *b=&v->backend;
    if(b->write(b->context,bank*SX_BANK_SECTORS+1,SX_BANK_SECTORS-1,v->work) || b->flush(b->context)) { return failure(v); }
    zero(v->header,512); copy(v->header,"SXFS8B02",8); put(v->header+8,2,4);
    put(v->header+12,hash(v->work,SX_PAYLOAD),4); put(v->header+16,generation,8);
    put(v->header+28,SX_SECTORS,4); put(v->header+32,SX_NODES,4); put(v->header+36,SX_PAYLOAD,4);
    put(v->header+24,hash(v->header,512),4);
    if(b->write(b->context,bank*SX_BANK_SECTORS,1,v->header) || b->flush(b->context)) { return failure(v); }
    return SX_OK;
}
static int load(struct sx_volume *v,unsigned int bank,unsigned char *p,uint64_t *generation)
{
    struct sx_backend *b=&v->backend;
    if(b->read(b->context,bank*SX_BANK_SECTORS,1,v->header)) { return failure(v); }
    uint32_t checksum=(uint32_t)get(v->header+24,4); put(v->header+24,0,4);
    uint64_t g=get(v->header+16,8);
    if(!equal(v->header,(const unsigned char *)"SXFS8B02",8) || get(v->header+8,4)!=2 || !g ||
       (bank==0 && !(g&1)) || (bank==1 && g!=1 && (g&1)) ||
       get(v->header+28,4)!=SX_SECTORS || get(v->header+32,4)!=SX_NODES || get(v->header+36,4)!=SX_PAYLOAD ||
       !empty(v->header+40,472) || checksum!=hash(v->header,512)) { return SX_CORRUPT; }
    uint32_t metadata=(uint32_t)get(v->header+12,4);
    if(b->read(b->context,bank*SX_BANK_SECTORS+1,SX_BANK_SECTORS-1,p)) { return failure(v); }
    if(metadata!=hash(p,SX_PAYLOAD)) { return SX_CORRUPT; }
    int r=validate(v,p,true); if(!r) { *generation=g; } return r;
}
static unsigned int allocate(struct sx_volume *v,unsigned int *cursor)
{
    while(*cursor<SX_SECTORS && (marked(v->reserved,*cursor) || link(v->work,*cursor))) { ++*cursor; }
    if(*cursor==SX_SECTORS) { return 0; }
    unsigned int i=(*cursor)++; setlink(v->work,i,END); return i;
}
/* Only changed sectors need replacement. Allocation preflight never writes. */
static int resize(struct sx_volume *v,struct sx_request *r,unsigned char *e)
{
    size_t oldsize=sx_size(e),size=r->op==SX_TRUNCATE ? r->size : oldsize;
    if(r->op==SX_WRITE && r->offset+r->size>size) { size=r->offset+r->size; }
    unsigned int oldcount=(unsigned int)get(e+42,2),count=(unsigned int)((size+511)/512),old=(unsigned int)get(e+40,2);
    zero(v->reserved,sizeof(v->reserved));
    for(unsigned int i=SX_DATA_START;i<SX_SECTORS;++i) { if(link(v->image,i)) { mark(v->reserved,i); } }
    unsigned int block=old;
    for(unsigned int i=0;i<oldcount;++i) { unsigned int next=link(v->image,block); setlink(v->work,block,0); setsum(v->work,block,0); block=next; }
    unsigned int first=0,previous=0,cursor=SX_DATA_START;
    block=old;
    for(unsigned int i=0;i<count;++i) {
        size_t start=(size_t)i*512;
        bool changed=i>=oldcount || (r->op==SX_WRITE && start<r->offset+r->size && start+512>r->offset) ||
            (r->op==SX_TRUNCATE && size<oldsize && i+1==count && size%512);
        unsigned int next=i<oldcount ? link(v->image,block) : END;
        unsigned int selected=changed ? allocate(v,&cursor) : block;
        if(!selected) { return SX_FULL; }
        if(previous) { setlink(v->work,previous,selected); } else { first=selected; }
        setlink(v->work,selected,END);
        if(!changed) { setsum(v->work,selected,sum(v->image,block)); }
        previous=selected; block=next;
    }
    put(e+36,size,4); put(e+40,first,2); put(e+42,count,2);
    int result=begin(v,1-v->bank); if(result) { return result; }
    unsigned int selected=first; block=old;
    for(unsigned int i=0;i<count;++i) {
        unsigned int next=i<oldcount ? link(v->image,block) : END;
        if(i>=oldcount || selected!=block) {
            zero(v->sector,512);
            if(i<oldcount) { result=read_sector(v,v->image,block); if(result) { return result==SX_IO ? result : failure(v); } }
            size_t start=(size_t)i*512;
            if(r->op==SX_WRITE) {
                size_t lo=start>r->offset ? start : r->offset,hi=start+512<r->offset+r->size ? start+512 : r->offset+r->size;
                if(lo<hi) { copy(v->sector+lo-start,(const unsigned char *)r->buffer+lo-r->offset,hi-lo); }
            }
            if(i+1==count && size%512) { zero(v->sector+size%512,512-size%512); }
            setsum(v->work,selected,hash(v->sector,512));
            if(v->backend.write(v->backend.context,selected,1,v->sector)) { return failure(v); }
        }
        selected=link(v->work,selected); block=next;
    }
    return SX_OK;
}
static int execute(struct sx_volume *v,struct sx_request *r)
{
    struct sx_backend *b=&v->backend; r->transferred=0;
    if(!b->fixture_authorized) { return SX_DENIED; }
    if(b->sectors!=SX_SECTORS || !b->read || !b->write || !b->flush) { return SX_UNSUPPORTED; }
    if(v->poisoned) { return SX_IO; }
    if(r->op==SX_FORMAT) {
        if(v->mounted) { return SX_BUSY; }
        zero(v->work,SX_PAYLOAD); v->work[0]=2;
        for(unsigned int i=0;i<SX_DATA_START;++i) { setlink(v->work,i,META); }
        int result=begin(v,0); if(result) { return result; } result=finish(v,0,1); if(result) { return result; }
        result=begin(v,1); return result ? result : finish(v,1,1);
    }
    if(r->op==SX_MOUNT) {
        if(v->mounted) { return SX_BUSY; }
        uint64_t a=0,c=0; int ra=load(v,0,v->image,&a); if(ra==SX_IO) { return ra; }
        int rc=load(v,1,v->work,&c); if(rc==SX_IO) { return rc; }
        if(ra && rc) { return SX_CORRUPT; }
        if(!ra && !rc && ((a==c && (a!=1 || !equal(v->image,v->work,SX_PAYLOAD))) ||
           (a>c && a-c!=1) || (c>a && c-a!=1))) { return SX_CORRUPT; }
        v->bank=ra || (!rc && c>a) ? 1u : 0u; v->generation=v->bank ? c : a;
        if(v->bank) { copy(v->image,v->work,SX_PAYLOAD); } v->mounted=true; return SX_OK;
    }
    if(!v->mounted) { return SX_INVALID; }
    if(r->op==SX_SYNC || r->op==SX_UNMOUNT) {
        if(b->flush(b->context)) { return failure(v); } if(r->op==SX_UNMOUNT) { v->mounted=false; } return SX_OK;
    }
    if(r->op==SX_READ) {
        if(!r->node || r->node>=SX_NODES || !entry(v->image,r->node)[0]) { return SX_NOENT; }
        unsigned char *e=entry(v->image,r->node); if(e[0]!=1) { return SX_UNSUPPORTED; }
        if(r->size && !r->buffer) { return SX_INVALID; }
        size_t size=sx_size(e),count=r->offset>=size ? 0 : size-r->offset; if(count>r->size) { count=r->size; }
        unsigned int block=(unsigned int)get(e+40,2);
        for(size_t i=0;i<r->offset/512 && count;++i) { block=link(v->image,block); }
        size_t done=0;
        while(done<count) {
            int result=read_sector(v,v->image,block); if(result) { return result==SX_IO ? result : failure(v); }
            size_t at=(r->offset+done)%512,n=512-at; if(n>count-done) { n=count-done; }
            copy((unsigned char *)r->buffer+done,v->sector+at,n); done+=n; block=link(v->image,block);
        }
        r->transferred=done; return SX_OK;
    }
    copy(v->work,v->image,SX_PAYLOAD); unsigned char *e=0; bool started=false;
    if(r->op==SX_CREATE || r->op==SX_MKDIR || r->op==SX_LOOKUP) {
        unsigned char name[32]={0};
        if(!r->name || r->parent>=SX_NODES || entry(v->work,r->parent)[0]!=2) { return SX_INVALID; }
        unsigned int length=0; while(length<32 && r->name[length]) { name[length]=(unsigned char)r->name[length]; ++length; }
        if(!name_ok(name)) { return SX_INVALID; }
        unsigned int free_node=0;
        for(unsigned int i=1;i<SX_NODES;++i) {
            e=entry(v->work,i); if(!e[0]) { if(!free_node) { free_node=i; } continue; }
            if(sx_parent(e)==r->parent && equal(sx_name(e),name,32)) {
                if(r->op!=SX_LOOKUP) { return SX_EXISTS; } r->node=i; return SX_OK;
            }
        }
        if(r->op==SX_LOOKUP) { return SX_NOENT; } if(!free_node) { return SX_FULL; }
        r->node=free_node; e=entry(v->work,free_node); e[0]=r->op==SX_CREATE ? 1 : 2;
        put(e+2,r->parent,2); copy(e+4,name,32);
    } else {
        if(!r->node || r->node>=SX_NODES || !entry(v->work,r->node)[0]) { return SX_NOENT; }
        e=entry(v->work,r->node);
        if(r->op==SX_REMOVE) {
            for(unsigned int i=1;i<SX_NODES;++i) { if(entry(v->work,i)[0] && sx_parent(entry(v->work,i))==r->node) { return SX_BUSY; } }
            unsigned int block=(unsigned int)get(e+40,2),count=(unsigned int)get(e+42,2);
            for(unsigned int i=0;i<count;++i) { unsigned int next=link(v->work,block); setlink(v->work,block,0); setsum(v->work,block,0); block=next; }
            zero(e,64);
        } else if(r->op==SX_WRITE || r->op==SX_TRUNCATE) {
            if(e[0]!=1) { return SX_UNSUPPORTED; }
            if(r->size>SX_MAX_FILE || (r->op==SX_WRITE && (r->offset>SX_MAX_FILE || r->size>SX_MAX_FILE-r->offset))) { return SX_FULL; }
            if(r->op==SX_WRITE && r->size && !r->buffer) { return SX_INVALID; }
            if(r->op==SX_WRITE && !r->size) { return SX_OK; }
            if(v->generation==UINT64_MAX) { return SX_FULL; }
            int result=resize(v,r,e); if(result) { return result; } started=true;
        } else { return SX_UNSUPPORTED; }
    }
    if(v->generation==UINT64_MAX) { return SX_FULL; }
    int result=validate(v,v->work,false); if(result) { return started ? failure(v) : result; }
    if(!started) { result=begin(v,1-v->bank); if(result) { return result; } }
    result=finish(v,1-v->bank,v->generation+1); if(result) { return result; }
    copy(v->image,v->work,SX_PAYLOAD); v->bank=1-v->bank; ++v->generation;
    if(r->op==SX_WRITE) { r->transferred=r->size; } return SX_OK;
}
int sx_exec(struct sx_volume *v,struct sx_request *r)
{
    if(!v || !r) { return SX_INVALID; }
    if(atomic_flag_test_and_set_explicit(&v->busy,memory_order_acquire)) { return SX_BUSY; }
    int result=execute(v,r); atomic_flag_clear_explicit(&v->busy,memory_order_release); return result;
}
