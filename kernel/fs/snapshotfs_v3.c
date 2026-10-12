#include <seyrix/snapshotfs.h>
#ifndef SEYRIX_PHASE8C
#error snapshotfs v3 is restricted to the isolated Phase8C build
#endif
_Static_assert(sizeof(size_t)==8,"SXFS v3 requires a 64-bit request ABI");
#ifdef SEYRIX_PHASE8C_INTERRUPT
void sxfs_commit_observe(unsigned int,uint64_t);
#define OBSERVE(stage) sxfs_commit_observe(stage,generation)
#else
#define OBSERVE(stage) ((void)0)
#endif
#define FAN 60u
static const unsigned int span[3]={1,60,3600};
static void copy(void *d,const void *s,size_t n)
{ unsigned char *a=d; const unsigned char *b=s; for(size_t i=0;i<n;++i) { a[i]=b[i]; } }
static void zero(void *p,size_t n) { unsigned char *a=p; for(size_t i=0;i<n;++i) { a[i]=0; } }
static bool empty(const unsigned char *p,size_t n) { for(size_t i=0;i<n;++i) { if(p[i]) { return false; } } return true; }
static bool equal(const unsigned char *a,const unsigned char *b,size_t n) { for(size_t i=0;i<n;++i) { if(a[i]!=b[i]) { return false; } } return true; }
static uint64_t get(const unsigned char *p,unsigned int n) { uint64_t a=0; for(unsigned int i=0;i<n;++i) { a|=(uint64_t)p[i]<<(8*i); } return a; }
static void put(unsigned char *p,uint64_t n,unsigned int z) { for(unsigned int i=0;i<z;++i) { p[i]=(unsigned char)(n>>(8*i)); } }
static uint32_t hash(const unsigned char *p) { uint32_t h=2166136261u; for(unsigned int i=0;i<512;++i) { h=(h^p[i])*16777619u; } return h; }
static struct sx_ref ref(const unsigned char *p) { return (struct sx_ref){(uint32_t)get(p,4),(uint32_t)get(p+4,4)}; }
static void setref(unsigned char *p,struct sx_ref r) { put(p,r.sector,4); put(p+4,r.checksum,4); }
static bool marked(const unsigned char *p,unsigned int i) { return (p[i/8]&(1u<<(i%8)))!=0; }
static void mark(unsigned char *p,unsigned int i) { p[i/8]|=(unsigned char)(1u<<(i%8)); }
static void clear(unsigned char *p,unsigned int i) { p[i/8]&=(unsigned char)~(1u<<(i%8)); }
/* Update only touched ownership bytes on ordinary transactions. The previous
 * delta reconciles the older retained bank without cloning a volume bitmap. */
static void owned(struct sx_volume *v,unsigned int sector,bool used)
{
    unsigned int byte=sector/8;
    if(!marked(v->changed_flags,byte)) { mark(v->changed_flags,byte); v->changed[v->changed_count++]=(uint16_t)byte; }
    if(used) { mark(v->seen,sector); } else { clear(v->seen,sector); }
}
static void rollback(struct sx_volume *v)
{
    for(unsigned int i=0;i<v->changed_count;++i) { unsigned int byte=v->changed[i]; v->seen[byte]=v->owners[v->bank][byte]; clear(v->changed_flags,byte); }
    v->changed_count=0; v->staged=0;
}
static int failure(struct sx_volume *v) { v->poisoned=true; return SX_IO; }
static int damage(struct sx_volume *v,int r) { return r==SX_CORRUPT ? failure(v) : r; }
static unsigned char *entry(unsigned char *p,unsigned int i) { return p+i*64u; }
static bool name_ok(const unsigned char *p)
{
    unsigned int n=0; while(n<32 && p[n]) { if(p[n]<33 || p[n]>126 || p[n]=='/' || p[n]=='\\' || p[n]==':') { return false; } ++n; }
    return n && n<32 && !(n==1 && p[0]=='.') && !(n==2 && p[0]=='.' && p[1]=='.') && empty(p+n,32-n);
}
static int read_page(struct sx_volume *v,struct sx_ref r,unsigned char *out)
{
    if(!r.sector) { if(r.checksum) { return SX_CORRUPT; } zero(out,512); return SX_OK; }
    if(r.sector<2 || r.sector>=SX_SECTORS) { return SX_CORRUPT; }
    for(unsigned int i=0;i<v->staged;++i) { if(v->pages[i].sector==r.sector) { copy(out,v->pages[i].bytes,512); return hash(out)==r.checksum ? SX_OK : SX_CORRUPT; } }
    struct sx_cache *c=&v->cache[r.sector%32];
    if(c->ref.sector==r.sector && c->ref.checksum==r.checksum) { copy(out,c->bytes,512); return SX_OK; }
    if(v->backend.read(v->backend.context,r.sector,1,out)) { return failure(v); }
    if(hash(out)!=r.checksum) { return SX_CORRUPT; }
    c->ref=r; copy(c->bytes,out,512); return SX_OK;
}
static bool map_ok(const unsigned char *p,unsigned int kind,unsigned int owner,unsigned int level,unsigned int base)
{ return equal(p,(const unsigned char *)"SXM3",4) && get(p+4,4)==kind && get(p+8,4)==level && get(p+12,4)==owner && get(p+16,4)==base && empty(p+20,12); }
static void map_init(unsigned char *p,unsigned int kind,unsigned int owner,unsigned int level,unsigned int base)
{ zero(p,512); copy(p,"SXM3",4); put(p+4,kind,4); put(p+8,level,4); put(p+12,owner,4); put(p+16,base,4); }
static int mapping(struct sx_volume *v,struct sx_ref root,unsigned int kind,unsigned int owner,unsigned int key,struct sx_ref *out)
{
    unsigned char bytes[512]; unsigned int base=0;
    for(unsigned int level=3;level--;) {
        if(!root.sector) { if(root.checksum) { return SX_CORRUPT; } *out=root; return SX_OK; }
        int r=read_page(v,root,bytes); if(r) { return r; }
        if(!map_ok(bytes,kind,owner,level,base)) { return SX_CORRUPT; }
        unsigned int i=(key-base)/span[level]; if(i>=FAN) { return SX_CORRUPT; }
        root=ref(bytes+32+i*8); base+=i*span[level];
    }
    *out=root; return SX_OK;
}
static int allocate(struct sx_volume *v,unsigned int *out)
{
    for(unsigned int n=0;n<SX_SECTORS-2;++n) {
        unsigned int i=v->cursor++; if(v->cursor>=SX_SECTORS) { v->cursor=2; }
        if(!marked(v->owners[0],i) && !marked(v->owners[1],i) && !marked(v->seen,i)) { owned(v,i,true); *out=i; return SX_OK; }
    }
    return SX_FULL;
}
static int stage(struct sx_volume *v,struct sx_ref old,unsigned int *index)
{
    for(unsigned int i=0;i<v->staged;++i) { if(old.sector && v->pages[i].sector==old.sector) { *index=i; return SX_OK; } }
    if(v->staged==32) { return SX_FULL; }
    unsigned int i=v->staged; struct sx_page *p=&v->pages[i];
    int r=read_page(v,old,p->bytes); if(r) { return r; }
    r=allocate(v,&p->sector); if(r) { return r; }
    p->metadata=false; p->old=old.sector; if(old.sector) { owned(v,old.sector,false); }
    ++v->staged; *index=i; return SX_OK;
}
static struct sx_ref staged_ref(struct sx_volume *v,unsigned int i) { return (struct sx_ref){v->pages[i].sector,hash(v->pages[i].bytes)}; }
/* Recursion depth is fixed at three, not disk-controlled. */
static int change_map(struct sx_volume *v,struct sx_ref old,unsigned int kind,unsigned int owner,unsigned int level,unsigned int base,unsigned int key,struct sx_ref value,struct sx_ref *out)
{
    unsigned int i; int r=stage(v,old,&i); if(r) { return r; }
    unsigned char *p=v->pages[i].bytes; v->pages[i].metadata=true;
    if(!old.sector) { map_init(p,kind,owner,level,base); }
    if(!map_ok(p,kind,owner,level,base)) { return SX_CORRUPT; }
    unsigned int at=(key-base)/span[level]; if(at>=FAN) { return SX_CORRUPT; }
    struct sx_ref child=value;
    if(level) { r=change_map(v,ref(p+32+at*8),kind,owner,level-1,base+at*span[level],key,value,&child); if(r) { return r; } }
    setref(p+32+at*8,child); *out=staged_ref(v,i); return SX_OK;
}
static int claim(unsigned char *bits,struct sx_ref r)
{
    if(!r.sector) { return r.checksum ? SX_CORRUPT : SX_OK; }
    if(r.sector<2 || r.sector>=SX_SECTORS || marked(bits,r.sector)) { return SX_CORRUPT; }
    mark(bits,r.sector); return SX_OK;
}
static int walk_file(struct sx_volume *v,struct sx_ref root,unsigned int owner,unsigned int level,unsigned int base,uint64_t size,unsigned char *bits,bool discard)
{
    if(!root.sector) { return root.checksum ? SX_CORRUPT : SX_OK; }
    int r=discard ? SX_OK : claim(bits,root); if(r) { return r; }
    unsigned char p[512]; r=read_page(v,root,p); if(r) { return r; }
    if(!map_ok(p,2,owner,level,base)) { return SX_CORRUPT; }
    if(discard) { owned(v,root.sector,false); }
    for(unsigned int i=0;i<FAN;++i) {
        struct sx_ref c=ref(p+32+i*8); unsigned int at=base+i*span[level];
        if(!c.sector) { if(c.checksum) { return SX_CORRUPT; } continue; }
        if((uint64_t)at*512>=size) { return SX_CORRUPT; }
        if(level) { r=walk_file(v,c,owner,level-1,at,size,bits,discard); }
        else {
            if(discard) { owned(v,c.sector,false); r=SX_OK; }
            else {
                r=claim(bits,c); if(r) { return r; }
                unsigned char data[512]; r=read_page(v,c,data);
                if(!r && size/512==at && size%512 && !empty(data+size%512,512-size%512)) { return SX_CORRUPT; }
            }
        }
        if(r) { return r; }
    }
    return SX_OK;
}
static int walk_inodes(struct sx_volume *v,struct sx_ref root,unsigned int level,unsigned int base,unsigned char *image,unsigned char *bits)
{
    if(!root.sector) { return root.checksum ? SX_CORRUPT : SX_OK; }
    int r=claim(bits,root); if(r) { return r; }
    unsigned char p[512]; r=read_page(v,root,p); if(r) { return r; }
    if(!map_ok(p,1,0,level,base)) { return SX_CORRUPT; }
    for(unsigned int i=0;i<FAN;++i) {
        struct sx_ref c=ref(p+32+i*8); unsigned int at=base+i*span[level];
        if(!c.sector) { if(c.checksum) { return SX_CORRUPT; } continue; }
        if(at>=SX_NODES) { return SX_CORRUPT; }
        if(level) { r=walk_inodes(v,c,level-1,at,image,bits); }
        else {
            r=claim(bits,c); if(r) { return r; }
            unsigned char inode[512]; r=read_page(v,c,inode); if(r) { return r; }
            if((get(inode,4)!=1 && get(inode,4)!=2) || !empty(inode+56,456) || sx_size(inode)>SX_MAX_FILE) { return SX_CORRUPT; }
            if(inode[0]==2 && (sx_size(inode) || !empty(inode+48,8))) { return SX_CORRUPT; }
            copy(entry(image,at),inode,64);
            if(inode[0]==1) { r=walk_file(v,ref(inode+48),at,2,0,sx_size(inode),bits,false); }
        }
        if(r) { return r; }
    }
    return SX_OK;
}
static int validate_names(unsigned char *image)
{
    unsigned char *root=entry(image,0); if(root[0]!=2 || !empty(root+1,63)) { return SX_CORRUPT; }
    for(unsigned int i=1;i<SX_NODES;++i) {
        unsigned char *e=entry(image,i); if(!e[0]) { continue; }
        if(sx_parent(e)>=SX_NODES || entry(image,sx_parent(e))[0]!=2 || !name_ok(sx_name(e))) { return SX_CORRUPT; }
        unsigned int p=i;
        for(unsigned int n=0;p;++n) { if(n>=SX_NODES || p>=SX_NODES || (entry(image,p)[0]!=2 && p!=i)) { return SX_CORRUPT; } p=sx_parent(entry(image,p)); }
        for(unsigned int j=1;j<i;++j) { unsigned char *f=entry(image,j); if(f[0] && sx_parent(f)==sx_parent(e) && equal(sx_name(f),sx_name(e),32)) { return SX_CORRUPT; } }
    }
    return SX_OK;
}
static int load(struct sx_volume *v,unsigned int bank,unsigned char *image,uint64_t *generation)
{
    unsigned char *h=v->header; zero(v->cache,sizeof(v->cache)); zero(image,SX_PAYLOAD); zero(v->owners[bank],sizeof(v->owners[bank]));
    if(v->backend.read(v->backend.context,bank,1,h)) { return failure(v); }
    uint32_t checksum=(uint32_t)get(h+12,4); put(h+12,0,4); uint64_t g=get(h+16,8);
    if(!equal(h,(const unsigned char *)"SXFS8C03",8) || get(h+8,4)!=3 || checksum!=hash(h) || !g ||
       (g&1)!=(bank==0) || get(h+24,4)!=SX_SECTORS || get(h+28,4)!=512 || get(h+32,4)!=SX_NODES ||
       get(h+36,4)!=FAN || get(h+40,8)!=SX_MAX_FILE || get(h+56,4)!=3 || !empty(h+60,452)) { return SX_CORRUPT; }
    v->roots[bank]=ref(h+48); if(!v->roots[bank].sector) { return SX_CORRUPT; }
    int r=walk_inodes(v,v->roots[bank],2,0,image,v->owners[bank]); if(!r) { r=validate_names(image); }
    if(!r) { *generation=g; } return r;
}
void sx_init(struct sx_volume *v,const struct sx_backend *b)
{
    v->backend=*b; v->busy=(atomic_flag)ATOMIC_FLAG_INIT; v->mounted=false; v->poisoned=false; v->bank=0; v->generation=0; v->staged=0; v->cursor=2; v->changed_count=0; v->previous_count=0; zero(v->changed_flags,sizeof(v->changed_flags));
    zero(v->image,SX_PAYLOAD); zero(v->work,SX_PAYLOAD); zero(v->owners,sizeof(v->owners)); zero(v->seen,sizeof(v->seen)); zero(v->roots,sizeof(v->roots)); zero(v->cache,sizeof(v->cache));
}
static int publish(struct sx_volume *v,struct sx_ref root,unsigned int bank,uint64_t generation)
{
    struct sx_backend *b=&v->backend;
    for(unsigned int i=0;i<v->staged;++i) { if(b->write(b->context,v->pages[i].sector,1,v->pages[i].bytes)) { return failure(v); } }
    OBSERVE(1);
    if(b->flush(b->context)) { return failure(v); }
    OBSERVE(2);
    unsigned char *h=v->header; zero(h,512); copy(h,"SXFS8C03",8); put(h+8,3,4); put(h+16,generation,8);
    put(h+24,SX_SECTORS,4); put(h+28,512,4); put(h+32,SX_NODES,4); put(h+36,FAN,4); put(h+40,SX_MAX_FILE,8); setref(h+48,root); put(h+56,3,4); put(h+12,hash(h),4);
    if(b->write(b->context,bank,1,h)) { return failure(v); }
    OBSERVE(3);
    if(b->flush(b->context)) { return failure(v); }
    for(unsigned int i=0;i<v->previous_count;++i) { unsigned int byte=v->previous[i]; v->owners[bank][byte]=v->seen[byte]; }
    for(unsigned int i=0;i<v->changed_count;++i) { unsigned int byte=v->changed[i]; v->owners[bank][byte]=v->seen[byte]; clear(v->changed_flags,byte); }
    v->previous_count=v->changed_count; copy(v->previous,v->changed,v->changed_count*sizeof(uint16_t)); v->changed_count=0;
    v->roots[bank]=root; v->bank=bank; v->generation=generation; v->staged=0; zero(v->cache,sizeof(v->cache)); return SX_OK;
}
/* Drop complete suffix subtrees; only boundary ancestors are rewritten. */
static int prune(struct sx_volume *v,struct sx_ref root,unsigned int owner,unsigned int level,unsigned int base,uint64_t oldsize,unsigned int keep,struct sx_ref *out)
{
    *out=root; if(!root.sector) { return root.checksum ? SX_CORRUPT : SX_OK; }
    if(base>=keep) { int r=walk_file(v,root,owner,level,base,oldsize,v->seen,true); *out=(struct sx_ref){0}; return r; }
    if((uint64_t)base+FAN*span[level]<=keep) { return SX_OK; }
    unsigned int ix; int r=stage(v,root,&ix); if(r) { return r; }
    unsigned char *p=v->pages[ix].bytes; v->pages[ix].metadata=true; if(!map_ok(p,2,owner,level,base)) { return SX_CORRUPT; }
    for(unsigned int i=0;i<FAN;++i) {
        struct sx_ref c=ref(p+32+i*8); unsigned int at=base+i*span[level];
        if(level) { struct sx_ref n; r=prune(v,c,owner,level-1,at,oldsize,keep,&n); if(r) { return r; } setref(p+32+i*8,n); }
        else if(at>=keep) { if(c.sector) { owned(v,c.sector,false); } setref(p+32+i*8,(struct sx_ref){0}); }
    }
    *out=staged_ref(v,ix); return SX_OK;
}
static int data_change(struct sx_volume *v,struct sx_ref *root,unsigned int node,unsigned int key,const unsigned char *input,size_t at,size_t count,size_t eof)
{
    struct sx_ref old; int r=mapping(v,*root,2,node,key,&old); if(r) { return r; }
    unsigned int ix; r=stage(v,old,&ix); if(r) { return r; }
    unsigned char *p=v->pages[ix].bytes; if(count) { copy(p+at,input,count); } if(eof<512) { zero(p+eof,512-eof); }
    return change_map(v,*root,2,node,2,0,key,staged_ref(v,ix),root);
}
static int execute(struct sx_volume *v,struct sx_request *q)
{
    q->transferred=0; struct sx_backend *b=&v->backend;
    if(!b->fixture_authorized) { return SX_DENIED; }
    if(b->sectors!=SX_SECTORS || !b->read || !b->write || !b->flush) { return SX_UNSUPPORTED; }
    if(v->poisoned) { return SX_IO; }
    if(q->op==SX_MOUNT) {
        if(v->mounted) { return SX_BUSY; } v->staged=0;
        uint64_t a=0,c=0; int ra=load(v,0,v->image,&a); if(ra==SX_IO) { return ra; }
        int rc=load(v,1,v->work,&c); if(rc==SX_IO) { return rc; }
        if(ra && rc) { return SX_CORRUPT; }
        if(!ra && !rc && (a>c ? a-c!=1 : c-a!=1)) { return SX_CORRUPT; }
        if(ra) { zero(v->owners[0],sizeof(v->owners[0])); v->roots[0]=(struct sx_ref){0}; }
        if(rc) { zero(v->owners[1],sizeof(v->owners[1])); v->roots[1]=(struct sx_ref){0}; }
        v->bank=ra || (!rc && c>a) ? 1 : 0; v->generation=v->bank ? c : a;
        if(v->bank) { copy(v->image,v->work,SX_PAYLOAD); }
        copy(v->seen,v->owners[v->bank],sizeof(v->seen)); v->changed_count=0; v->previous_count=0; zero(v->changed_flags,sizeof(v->changed_flags));
        for(unsigned int i=0;i<sizeof(v->seen);++i) { if(v->owners[v->bank][i]!=v->owners[1-v->bank][i]) { v->previous[v->previous_count++]=(uint16_t)i; } }
        v->mounted=true; return SX_OK;
    }
    if(q->op==SX_FORMAT) {
        if(v->mounted) { return SX_BUSY; }
        zero(v->header,512);
        if(b->write(b->context,0,1,v->header) || b->write(b->context,1,1,v->header) || b->flush(b->context)) { return failure(v); }
        zero(v->owners,sizeof(v->owners)); zero(v->seen,sizeof(v->seen)); zero(v->cache,sizeof(v->cache)); v->staged=0; v->changed_count=0; v->previous_count=0; zero(v->changed_flags,sizeof(v->changed_flags));
        unsigned int i; int r=stage(v,(struct sx_ref){0},&i); if(r) { return r; } v->pages[i].bytes[0]=2; v->pages[i].metadata=true;
        struct sx_ref root; r=change_map(v,(struct sx_ref){0},1,0,2,0,0,staged_ref(v,i),&root);
        return r ? r : publish(v,root,0,1);
    }
    if(!v->mounted) { return SX_INVALID; }
    if(q->op==SX_SYNC || q->op==SX_UNMOUNT) { if(b->flush(b->context)) { return failure(v); } if(q->op==SX_UNMOUNT) { v->mounted=false; } return SX_OK; }
    unsigned int node=q->node;
    if(q->op==SX_CREATE || q->op==SX_MKDIR || q->op==SX_LOOKUP) {
        unsigned char name[32]={0}; if(!q->name || q->parent>=SX_NODES || entry(v->image,q->parent)[0]!=2) { return SX_INVALID; }
        for(unsigned int i=0;i<32 && q->name[i];++i) { name[i]=(unsigned char)q->name[i]; }
        if(!name_ok(name)) { return SX_INVALID; }
        node=0;
        for(unsigned int i=1;i<SX_NODES;++i) {
            unsigned char *e=entry(v->image,i); if(!e[0]) { if(!node) { node=i; } continue; }
            if(sx_parent(e)==q->parent && equal(sx_name(e),name,32)) { if(q->op==SX_LOOKUP) { q->node=i; return SX_OK; } return SX_EXISTS; }
        }
        if(q->op==SX_LOOKUP) { return SX_NOENT; } if(!node) { return SX_FULL; }
    } else if(!node || node>=SX_NODES || !entry(v->image,node)[0]) { return SX_NOENT; }
    unsigned char inode[512]={0}; copy(inode,entry(v->image,node),64); uint64_t oldsize=sx_size(inode);
    struct sx_ref file=ref(inode+48);
    if(q->op==SX_READ) {
        if(inode[0]!=1) { return SX_UNSUPPORTED; } if(q->size && !q->buffer) { return SX_INVALID; }
        size_t count=q->offset>=oldsize ? 0 : (size_t)oldsize-q->offset; if(count>q->size) { count=q->size; }
        size_t done=0; unsigned char data[512];
        while(done<count) {
            size_t offset=q->offset+done,at=offset%512,n=512-at; if(n>count-done) { n=count-done; }
            struct sx_ref r; int result=mapping(v,file,2,node,(unsigned int)(offset/512),&r); if(result) { return damage(v,result); }
            result=read_page(v,r,data); if(result) { return damage(v,result); } copy((unsigned char *)q->buffer+done,data+at,n); done+=n;
        }
        q->transferred=done; return SX_OK;
    }
    if(v->generation==UINT64_MAX) { return SX_FULL; }
    if(q->op==SX_WRITE || q->op==SX_TRUNCATE) {
        if(inode[0]!=1) { return SX_UNSUPPORTED; }
        if(q->size>SX_MAX_FILE || (q->op==SX_WRITE && (q->offset>SX_MAX_FILE || q->size>SX_MAX_FILE-q->offset || q->size>4096))) { return SX_FULL; }
        if(q->op==SX_WRITE && q->size && !q->buffer) { return SX_INVALID; }
        if(q->op==SX_WRITE && !q->size) { return SX_OK; }
    } else if(q->op==SX_REMOVE) {
        for(unsigned int i=1;i<SX_NODES;++i) { if(entry(v->image,i)[0] && sx_parent(entry(v->image,i))==node) { return SX_BUSY; } }
    } else if(q->op!=SX_CREATE && q->op!=SX_MKDIR) { return SX_UNSUPPORTED; }
    v->staged=0;
    int result=SX_OK;
    if(q->op==SX_CREATE || q->op==SX_MKDIR) {
        zero(inode,512); inode[0]=q->op==SX_CREATE ? 1 : 2; put(inode+4,q->parent,4);
        for(unsigned int i=0;i<31 && q->name[i];++i) { inode[8+i]=(unsigned char)q->name[i]; }
    } else if(q->op==SX_WRITE) {
        uint64_t size=oldsize; if(q->offset+q->size>size) { size=q->offset+q->size; }
        size_t done=0;
        while(done<q->size && !result) {
            size_t offset=q->offset+done,at=offset%512,n=512-at; if(n>q->size-done) { n=q->size-done; }
            size_t eof=(offset/512==size/512 && size%512) ? size%512 : 512;
            result=data_change(v,&file,node,(unsigned int)(offset/512),(const unsigned char *)q->buffer+done,at,n,eof); done+=n;
        }
        put(inode+40,size,8); setref(inode+48,file);
    } else if(q->op==SX_TRUNCATE) {
        if(q->size<oldsize) {
            result=prune(v,file,node,2,0,oldsize,(unsigned int)((q->size+511)/512),&file);
            if(!result && q->size%512) {
                struct sx_ref tail; result=mapping(v,file,2,node,(unsigned int)(q->size/512),&tail);
                if(!result && tail.sector) { result=data_change(v,&file,node,(unsigned int)(q->size/512),0,0,0,q->size%512); }
            }
        }
        put(inode+40,q->size,8); setref(inode+48,file);
    } else if(q->op==SX_REMOVE && inode[0]==1) { result=walk_file(v,file,node,2,0,oldsize,v->seen,true); }
    struct sx_ref old,root=v->roots[v->bank];
    if(!result) { result=mapping(v,root,1,0,node,&old); }
    if(!result) {
        struct sx_ref value={0};
        if(q->op==SX_REMOVE) { if(old.sector) { owned(v,old.sector,false); } zero(inode,512); }
        else { unsigned int ix; result=stage(v,old,&ix); if(!result) { copy(v->pages[ix].bytes,inode,512); v->pages[ix].metadata=true; value=staged_ref(v,ix); } }
        if(!result) { result=change_map(v,root,1,0,2,0,node,value,&root); }
    }
    if(result) { rollback(v); return damage(v,result); }
    result=publish(v,root,1-v->bank,v->generation+1);
    if(!result) { copy(entry(v->image,node),inode,64); q->node=node; if(q->op==SX_WRITE) { q->transferred=q->size; } }
    return result;
}
int sx_exec(struct sx_volume *v,struct sx_request *q)
{
    if(!v || !q) { return SX_INVALID; }
    if(atomic_flag_test_and_set_explicit(&v->busy,memory_order_acquire)) { return SX_BUSY; }
    int r=execute(v,q); atomic_flag_clear_explicit(&v->busy,memory_order_release); return r;
}
