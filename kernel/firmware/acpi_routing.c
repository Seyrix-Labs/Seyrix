#include <seyrix/pci_routing.h>
/* This is a routing evaluator, not a general AML execution engine. */
#define PATH_SIZE 96u
#define DEPTH 32u
struct node { char path[PATH_SIZE]; uint16_t parent; uint8_t kind, flags; const uint8_t *data, *end; bool override; uint64_t integer; };
struct value { uint8_t kind; uint64_t integer; const uint8_t *data, *end; uint16_t scope; };
struct prt { uint16_t scope; uint8_t device, pin; uint16_t function; struct pci_intx_route route; };
static uint8_t bytes[AML_MAX_BYTES];
static struct node nodes[AML_MAX_NODES];
static struct prt entries[ACPI_MAX_PRT];
static struct acpi_pci_root roots[ACPI_MAX_ROOTS];
static unsigned int byte_count, node_count, entry_count, root_count;
static bool failed, finished;
static size_t slen(const char *s) { size_t n=0; while (s[n]) { ++n; } return n; }
static bool equal(const char *a,const char *b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }
static uint64_t le(const uint8_t *p,unsigned int n) { uint64_t v=0; for (unsigned int i=0;i<n;++i) { v|=(uint64_t)p[i]<<(8*i); } return v; }
static bool pkg(const uint8_t **p,const uint8_t *end,const uint8_t **limit)
{
    if (*p>=end) { return false; } const uint8_t *start=*p;
    unsigned int extra=**p>>6; uint32_t n=extra ? **p & 15u : **p & 63u; ++*p;
    if ((size_t)(end-*p)<extra || (extra && (start[0]&0x30))) { return false; }
    for (unsigned int i=0;i<extra;++i) { n|=(uint32_t)*(*p)++<<(4+8*i); }
    if (n<(unsigned int)(*p-start) || n>(size_t)(end-start)) { return false; }
    *limit=start+n; return true;
}
static bool segchar(uint8_t c,bool first) { return c=='_' || (c>='A' && c<='Z') || (!first && c>='0' && c<='9'); }
static int find(const char *path) { for (unsigned int i=0;i<node_count;++i) { if (equal(nodes[i].path,path)) { return (int)i; } } return -1; }
static bool name(const uint8_t **p,const uint8_t *end,uint16_t scope,char *path,bool lookup)
{
    if (*p>=end || scope>=node_count) { return false; }
    bool absolute=**p=='\\', parent=false;
    if (absolute) { ++*p; scope=0; }
    while (*p<end && **p=='^') { if (!scope) { return false; } scope=nodes[scope].parent; ++*p; parent=true; }
    unsigned int count=1;
    if (*p>=end) { return false; }
    if (**p==0) { ++*p; count=0; }
    else if (**p==0x2e) { ++*p; count=2; }
    else if (**p==0x2f) { ++*p; if (*p>=end || !**p) { return false; } count=*(*p)++; }
    if (count>20 || (size_t)(end-*p)<count*4u) { return false; }
    const uint8_t *segments=*p;
    for (unsigned int j=0;j<count*4;++j) { if (!segchar(segments[j],!(j%4))) { return false; } }
    *p+=count*4;
    do {
        size_t n=slen(nodes[scope].path);
        if (n+count*5>=PATH_SIZE) { return false; }
        for (size_t i=0;i<=n;++i) { path[i]=nodes[scope].path[i]; }
        for (unsigned int j=0;j<count;++j) { if (n>1) { path[n++]='.'; } for (unsigned int k=0;k<4;++k) { path[n++]=(char)segments[j*4+k]; } }
        path[n]=0;
        if (!lookup || absolute || parent || count!=1 || find(path)>=0 || !scope) { break; }
        scope=nodes[scope].parent;
    } while (true);
    return true;
}
static bool string_path(const uint8_t *p,const uint8_t *end,uint16_t scope,char *path)
{
    uint8_t encoded[128],segments[80]; unsigned int prefix=0,count=0;
    if (p<end && *p=='\\') { encoded[prefix++]=*p++; }
    while (p<end && *p=='^') { if (prefix>=DEPTH) { return false; } encoded[prefix++]=*p++; }
    while (p<end) {
        if (count==20) { return false; } unsigned int n=0;
        while (p<end && *p!='.') {
            if (n==4 || !segchar(*p,n==0)) { return false; } segments[count*4+n++]=*p++;
        }
        if (!n) { return false; } while (n<4) { segments[count*4+n++]='_'; } ++count;
        if (p<end && ++p==end) { return false; }
    }
    if (!count) { return false; }
    if (count==2) { encoded[prefix++]=0x2e; }
    else if (count>2) { encoded[prefix++]=0x2f; encoded[prefix++]=(uint8_t)count; }
    for (unsigned int i=0;i<count*4;++i) { encoded[prefix++]=segments[i]; }
    const uint8_t *q=encoded;
    return name(&q,encoded+prefix,scope,path,true) && q==encoded+prefix;
}
static int add(const char *path,uint16_t parent,uint8_t kind)
{
    int prior=find(path);
    if (prior>=0) { return kind==1 && nodes[prior].kind==1 ? prior : -1; }
    if (node_count==AML_MAX_NODES) { return -1; }
    char prefix[PATH_SIZE]; size_t last=0;
    for (size_t i=0;path[i];++i) { if (path[i]=='.') { last=i; } }
    if (last) {
        for (size_t i=0;i<last;++i) { prefix[i]=path[i]; } prefix[last]=0;
        int lexical=find(prefix); if (lexical<0 || nodes[lexical].kind!=1) { return -1; } parent=(uint16_t)lexical;
    } else { parent=0; }
    struct node *n=&nodes[node_count]; *n=(struct node){.parent=parent,.kind=kind};
    for (size_t i=0;i<=slen(path);++i) { n->path[i]=path[i]; }
    return (int)node_count++;
}
static bool skip_value(const uint8_t **p,const uint8_t *end,uint16_t scope,unsigned int depth)
{
    if (*p>=end || depth==DEPTH) { return false; } uint8_t op=*(*p)++;
    unsigned int n=op==0x0a ? 1 : op==0x0b ? 2 : op==0x0c ? 4 : op==0x0e ? 8 : 0;
    if (n) { if ((size_t)(end-*p)<n) { return false; } *p+=n; return true; }
    if (op==0 || op==1 || op==0xff) { return true; }
    if (op==0x0d) { while (*p<end && **p) { ++*p; } if (*p==end) { return false; } ++*p; return true; }
    if (op==0x11 || op==0x12 || op==0x13) { const uint8_t *limit; if (!pkg(p,end,&limit)) { return false; } *p=limit; return true; }
    --*p; char path[PATH_SIZE]; return name(p,end,scope,path,false);
}
static bool terms(const uint8_t *p,const uint8_t *end,uint16_t scope,unsigned int depth)
{
    if (depth==DEPTH) { return false; }
    while (p<end) {
        uint8_t op=*p++; char path[PATH_SIZE]; const uint8_t *limit;
        if (op==0x10 || op==0x14 || (op==0x5b && p<end && (*p==0x82 || *p==0x83 || *p==0x84 || *p==0x85))) {
            uint8_t ext=op==0x5b ? *p++ : 0;
            if (!pkg(&p,end,&limit) || !name(&p,limit,scope,path,false)) { return false; }
            if (op!=0x10 && find(path)>=0) { return false; }
            int index=add(path,scope,op==0x14 ? 3 : 1); if (index<0) { return false; }
            struct node *n=&nodes[index];
            if (op==0x14) { if (p==limit) { return false; } n->flags=*p++; n->data=p; n->end=limit; }
            else {
                unsigned int extra=ext==0x83 ? 6 : ext==0x84 ? 3 : 0;
                if ((size_t)(limit-p)<extra) { return false; } p+=extra;
                if (!terms(p,limit,(uint16_t)index,depth+1)) { return false; }
            }
            p=limit;
        } else if (op==0x08 || op==0x06) {
            const uint8_t *alias=p;
            if (!name(&p,end,scope,path,false)) { return false; }
            const uint8_t *alias_end=p;
            if (op==0x06 && !name(&p,end,scope,path,false)) { return false; }
            int index=add(path,scope,2); if (index<0) { return false; }
            nodes[index].data=op==0x06 ? alias : p;
            if (op==0x08 && !skip_value(&p,end,scope,0)) { return false; }
            nodes[index].end=op==0x06 ? alias_end : p;
        } else if (op==0x5b) {
            if (p==end) { return false; } uint8_t ext=*p++;
            if (ext==0x81 || ext==0x86 || ext==0x87) { if (!pkg(&p,end,&limit)) { return false; } p=limit; }
            else if (ext==0x80) {
                if (!name(&p,end,scope,path,false) || p==end) { return false; } ++p;
                if (!skip_value(&p,end,scope,0) || !skip_value(&p,end,scope,0)) { return false; }
            } else if (ext==1 || ext==2) {
                if (!name(&p,end,scope,path,false) || (ext==1 && p==end)) { return false; } if (ext==1) { ++p; }
            } else { return false; }
        } else if (op==0x15) {
            if (!name(&p,end,scope,path,false) || end-p<2) { return false; } p+=2;
        } else if (op==0xa3) { /* Noop */ }
        else { return false; }
    }
    return p==end;
}
static bool eval(const uint8_t **p,const uint8_t *end,uint16_t scope,struct value *v,unsigned int depth);
static bool statements(const uint8_t *p,const uint8_t *end,uint16_t scope,struct value *v,unsigned int depth,bool *returned)
{
    if (depth==DEPTH) { return false; }
    while (p<end) {
        uint8_t op=*p++;
        if (op==0xa4) { *returned=true; return eval(&p,end,scope,v,depth+1) && p==end; }
        if (op==0xa0) {
            const uint8_t *limit; struct value condition;
            if (!pkg(&p,end,&limit) || !eval(&p,limit,scope,&condition,depth+1) || condition.kind!=0) { return false; }
            if (condition.integer && !statements(p,limit,scope,v,depth+1,returned)) { return false; }
            p=limit;
            if (p<end && *p==0xa1) {
                ++p; if (!pkg(&p,end,&limit)) { return false; }
                if (!condition.integer && !statements(p,limit,scope,v,depth+1,returned)) { return false; } p=limit;
            }
            if (*returned) { return p==end; }
        } else if (op!=0xa3) { return false; }
    }
    return true;
}
static bool object(unsigned int index,struct value *v,unsigned int depth)
{
    if (depth==DEPTH || index>=node_count) { return false; } struct node *n=&nodes[index];
    if (n->override) { *v=(struct value){.integer=n->integer}; return true; }
    if (n->kind==3) {
        if (n->flags & 7) { return false; } bool returned=false;
        return statements(n->data,n->end,n->parent,v,depth+1,&returned) && returned;
    }
    if (n->kind!=2) { return false; } const uint8_t *p=n->data;
    return eval(&p,n->end,n->parent,v,depth+1) && p==n->end;
}
static bool eval(const uint8_t **p,const uint8_t *end,uint16_t scope,struct value *v,unsigned int depth)
{
    if (*p>=end || depth==DEPTH) { return false; } uint8_t op=*(*p)++; *v=(struct value){.scope=scope};
    unsigned int n=op==0x0a ? 1 : op==0x0b ? 2 : op==0x0c ? 4 : op==0x0e ? 8 : 0;
    if (n) { if ((size_t)(end-*p)<n) { return false; } v->integer=le(*p,n); *p+=n; return true; }
    if (op==0 || op==1 || op==0xff) { v->integer=op==0xff ? UINT64_MAX : op; return true; }
    if (op==0x0d) { v->kind=1; v->data=*p; while (*p<end && **p) { ++*p; } if (*p==end) { return false; } v->end=*p; ++*p; return true; }
    if (op==0x12 || op==0x11) {
        const uint8_t *limit; if (!pkg(p,end,&limit)) { return false; }
        v->kind=op==0x12 ? 2 : 3; v->data=*p; v->end=limit; *p=limit;
        if (op==0x11) {
            const uint8_t *q=v->data; struct value size;
            if (!eval(&q,limit,scope,&size,depth+1) || size.kind || size.integer!=(uint64_t)(limit-q)) { return false; } v->data=q;
        }
        return true;
    }
    if (op==0x93 || op==0x92) {
        struct value a,b; if (!eval(p,end,scope,&a,depth+1) || a.kind) { return false; }
        if (op==0x92) { v->integer=!a.integer; return true; }
        if (!eval(p,end,scope,&b,depth+1) || b.kind) { return false; } v->integer=a.integer==b.integer; return true;
    }
    --*p; char path[PATH_SIZE]; if (!name(p,end,scope,path,true)) { return false; } int index=find(path);
    return index>=0 && object((unsigned int)index,v,depth+1);
}
static int member(uint16_t scope,const char *suffix)
{
    char path[PATH_SIZE]; size_t n=slen(nodes[scope].path);
    if (n+6>=PATH_SIZE) { return -1; }
    for (size_t i=0;i<n;++i) { path[i]=nodes[scope].path[i]; } if (n>1) { path[n++]='.'; }
    for (unsigned int i=0;i<4;++i) { path[n++]=suffix[i]; } path[n]=0; return find(path);
}
static bool identity(uint16_t node,const char *string,uint32_t encoded)
{
    int id=member(node,"_HID"); struct value v; if (id<0 || !object((unsigned int)id,&v,0)) { return false; }
    if (!v.kind) { return v.integer==encoded; }
    if (v.kind!=1 || v.end-v.data!=7) { return false; }
    for (unsigned int i=0;i<7;++i) { if (v.data[i]!=(uint8_t)string[i]) { return false; } } return true;
}
static bool number(uint16_t node,const char *suffix,uint64_t fallback,uint64_t *result)
{
    int index=member(node,suffix); if (index<0) { *result=fallback; return true; }
    struct value v; if (!object((unsigned int)index,&v,0) || v.kind) { return false; } *result=v.integer; return true;
}
static bool resource(const uint8_t **p,const uint8_t *end,uint8_t *tag,const uint8_t **data,size_t *n)
{
    if (*p==end) { return false; } *tag=*(*p)++;
    if (*tag & 128) { if (end-*p<2) { return false; } *n=(size_t)le(*p,2); *p+=2; } else { *n=*tag & 7; }
    if (*n>(size_t)(end-*p)) { return false; } *data=*p; *p+=*n; return true;
}
bool acpi_irq_resource(const uint8_t *p,size_t length,uint32_t index,struct pci_intx_route *out)
{
    if (!p || !out || !length) { return false; } const uint8_t *start=p,*end=p+length; unsigned int descriptor=0,interrupts=0; bool found=false,ended=false;
    struct pci_intx_route r=*out;
    while (p<end) {
        uint8_t tag; const uint8_t *d; size_t n; if (!resource(&p,end,&tag,&d,&n)) { return false; }
        if (tag==0x79) { if (n!=1 || p!=end) { return false; } if (*d) { uint8_t sum=0; for (size_t i=0;i<length;++i) { sum=(uint8_t)(sum+start[i]); } if (sum) { return false; } } ended=true; break; }
        bool irq=(tag & 0xf8)==0x20, extended=tag==0x89;
        if (irq || extended) {
            ++interrupts; if (interrupts>1 || descriptor!=index) { return false; }
            if (irq) {
                if (n!=2 && n!=3) { return false; } uint16_t mask=(uint16_t)le(d,2); if (!mask || (mask & (mask-1))) { return false; }
                r.gsi=0; while (!(mask & (1u<<r.gsi))) { ++r.gsi; }
                uint8_t flags=n==3 ? d[2] : 1; if (flags & ~0x39u) { return false; }
                r.level=!(flags & 1); r.low=(flags & 8)!=0; r.shared=(flags & 16)!=0;
            } else {
                if (n!=6 || d[1]!=1 || !(d[0]&1) || (d[0]&0xe0)) { return false; }
                r.gsi=(uint32_t)le(d+2,4); r.level=!(d[0]&2); r.low=(d[0]&4)!=0; r.shared=(d[0]&8)!=0;
            }
            if (r.gsi==UINT32_MAX) { return false; } found=true;
        } else if (!(tag & 128) && ((tag & 0x78)==0x30 || (tag & 0x78)==0x38)) { return false; }
        ++descriptor;
    }
    if (!ended || !found) { return false; } *out=r; return true;
}
bool acpi_bus_resource(const uint8_t *p,size_t length,uint8_t *first,uint8_t *last)
{
    if (!p || !first || !last) { return false; } const uint8_t *start=p,*end=p+length; bool found=false;
    while (p<end) {
        uint8_t tag; const uint8_t *d; size_t n; if (!resource(&p,end,&tag,&d,&n)) { return false; }
        if (tag==0x79) {
            if (n!=1 || p!=end || !found) { return false; }
            if (*d) { uint8_t sum=0; for (size_t i=0;i<length;++i) { sum=(uint8_t)(sum+start[i]); } if (sum) { return false; } }
            return true;
        }
        unsigned int width=tag==0x88 ? 2 : tag==0x87 ? 4 : tag==0x8a ? 8 : 0;
        if (width && n>=3 && d[0]==2) {
            if (found || n!=3+5*width || (d[1]&1) || (d[1]&12)!=12 || d[2] || le(d+3,width) || le(d+3+3*width,width)) { return false; }
            uint64_t a=le(d+3+width,width),b=le(d+3+2*width,width),len=le(d+3+4*width,width);
            if (a>b || b>255 || len!=b-a+1) { return false; } *first=(uint8_t)a; *last=(uint8_t)b; found=true;
        }
    }
    return false;
}
void acpi_routing_reset(void)
{
    byte_count=entry_count=root_count=0; node_count=1; failed=finished=false; nodes[0]=(struct node){.kind=1}; nodes[0].path[0]='\\';
}
bool acpi_routing_load(const uint8_t *p,size_t length)
{
    if (finished || failed || !p || !length || length>AML_MAX_BYTES-byte_count) { failed=true; return false; }
    if (!node_count) { acpi_routing_reset(); }
    uint8_t *copy=bytes+byte_count; for (size_t i=0;i<length;++i) { copy[i]=p[i]; } byte_count+=(unsigned int)length;
    if (!terms(copy,copy+length,0,0)) { failed=true; } return !failed;
}
static bool pic_mode(void)
{
    int index=member(0,"_PIC"); if (index<0) { return true; } struct node *m=&nodes[index];
    /* Only Store(Arg0, existing integer Name), optional Noops: no I/O. */
    const uint8_t *p=m->data; if (m->kind!=3 || (m->flags & 7)!=1 || m->end-p<3 || *p++!=0x70 || *p++!=0x68) { return false; }
    char path[PATH_SIZE]; if (!name(&p,m->end,0,path,true)) { return false; }
    while (p<m->end && *p==0xa3) { ++p; } if (p!=m->end) { return false; }
    int target=find(path); struct value v;
    if (target<0 || nodes[target].kind!=2 || !object((unsigned int)target,&v,0) || v.kind) { return false; }
    uint8_t op=*nodes[target].data;
    if (op!=0 && op!=1 && op!=0xff && op!=0x0a && op!=0x0b && op!=0x0c && op!=0x0e) { return false; }
    nodes[target].override=true; nodes[target].integer=1; return true;
}
static bool reference_graph(void)
{
    /* Reject static Name/Alias cycles, including unused ones, without executing
     * unrelated methods or reading opaque firmware fields. */
    for (unsigned int first=1;first<node_count;++first) {
        unsigned int chain[DEPTH],count=0,index=first;
        while (nodes[index].kind==2) {
            struct node *n=&nodes[index];
            if (n->data==n->end || (!segchar(*n->data,true) && *n->data!='\\' && *n->data!='^' && *n->data!=0x2e && *n->data!=0x2f)) { break; }
            for (unsigned int i=0;i<count;++i) { if (chain[i]==index) { return false; } }
            if (count==DEPTH) { return false; } chain[count++]=index;
            const uint8_t *p=n->data; char path[PATH_SIZE];
            if (!name(&p,n->end,n->parent,path,true) || p!=n->end) { break; }
            int next=find(path); if (next<0) { break; } index=(unsigned int)next;
        }
    }
    return true;
}
static bool parse_prt(uint16_t scope,unsigned int index)
{
    struct value table; if (!object(index,&table,0) || table.kind!=2 || table.data==table.end) { return false; }
    const uint8_t *p=table.data; unsigned int count=*p++;
    for (unsigned int i=0;i<count;++i) {
        struct value row; if (!eval(&p,table.end,table.scope,&row,0) || row.kind!=2 || row.end-row.data<1 || *row.data!=4 || entry_count==ACPI_MAX_PRT) { return false; }
        const uint8_t *q=row.data+1; struct value addr,pin,source,offset;
        if (!eval(&q,row.end,row.scope,&addr,0) || addr.kind || addr.integer>0x1fffff ||
            !eval(&q,row.end,row.scope,&pin,0) || pin.kind || pin.integer>3) { return false; }
        uint16_t fn=(uint16_t)addr.integer; if (fn!=65535 && fn>7) { return false; }
        struct pci_intx_route route={.scope=scope,.source=UINT16_MAX,.pin=(uint8_t)pin.integer,.low=true,.level=true,.shared=true};
        /* Package source is a namespace reference, not an evaluated Device. */
        if (q==row.end) { return false; }
        if (*q==0 || *q==0x0a || *q==0x0b || *q==0x0c || *q==0x0e) {
            if (!eval(&q,row.end,row.scope,&source,0) || source.kind || source.integer) { return false; }
        } else {
            char path[PATH_SIZE];
            if (*q==0x0d && row.end-q>=2 && !q[1]) {
                q+=2; path[0]=0;
            } else if (*q==0x0d) {
                const uint8_t *start=++q;
                while (q<row.end && *q) { ++q; }
                if (q==row.end || !string_path(start,q,row.scope,path)) { return false; } ++q;
            } else if (!name(&q,row.end,row.scope,path,true)) { return false; }
            if (path[0]) {
                int link=find(path); if (link<0 || !identity((uint16_t)link,"PNP0C0F",0x0f0cd041)) { return false; }
                route.source=(uint16_t)link;
            }
        }
        if (!eval(&q,row.end,row.scope,&offset,0) || offset.kind || offset.integer>=UINT32_MAX || q!=row.end) { return false; }
        route.source_index=(uint32_t)offset.integer;
        if (route.source==UINT16_MAX) { route.gsi=(uint32_t)offset.integer; }
        else {
            int crs=member(route.source,"_CRS"); struct value buffer;
            if (crs<0 || !object((unsigned int)crs,&buffer,0) || buffer.kind!=3 ||
                !acpi_irq_resource(buffer.data,(size_t)(buffer.end-buffer.data),(uint32_t)offset.integer,&route)) { return false; }
        }
        for (unsigned int j=0;j<entry_count;++j) {
            struct prt *old=&entries[j];
            if (old->route.gsi==route.gsi && (old->route.low!=route.low || old->route.level!=route.level || old->route.shared!=route.shared)) { return false; }
            if (old->scope==scope && old->device==(addr.integer>>16) && old->pin==pin.integer &&
                (old->function==fn || old->function==65535 || fn==65535)) { return false; }
        }
        entries[entry_count++]=(struct prt){scope,(uint8_t)(addr.integer>>16),(uint8_t)pin.integer,fn,route};
    }
    return p==table.end;
}
bool acpi_routing_finish(void)
{
    if (finished) { return !failed; } finished=true;
    if (failed || !reference_graph() || !pic_mode()) { failed=true; return false; }
    for (unsigned int i=1;i<node_count;++i) {
        if (nodes[i].kind!=1) { continue; }
        if (identity((uint16_t)i,"PNP0A03",0x030ad041) || identity((uint16_t)i,"PNP0A08",0x080ad041)) {
            uint64_t segment,bus; uint8_t first=0,last=255;
            int crs=member((uint16_t)i,"_CRS"); struct value buffer;
            if (!number((uint16_t)i,"_SEG",0,&segment) || segment>65535 || !number((uint16_t)i,"_BBN",0,&bus) || bus>255 || root_count==ACPI_MAX_ROOTS) { failed=true; break; }
            if (crs>=0 && (!object((unsigned int)crs,&buffer,0) || buffer.kind!=3 || !acpi_bus_resource(buffer.data,(size_t)(buffer.end-buffer.data),&first,&last))) { failed=true; break; }
            if (bus<first || bus>last) { failed=true; break; } first=(uint8_t)bus;
            for (unsigned int j=0;j<root_count;++j) { if (roots[j].segment==segment && first<=roots[j].last_bus && roots[j].first_bus<=last) { failed=true; } }
            roots[root_count++]=(struct acpi_pci_root){(uint16_t)segment,(uint16_t)i,first,last};
        }
        int prt=member((uint16_t)i,"_PRT"); if (prt>=0 && !parse_prt((uint16_t)i,(unsigned int)prt)) { failed=true; break; }
    }
    if (failed) { root_count=entry_count=0; } return !failed && root_count;
}
unsigned int acpi_pci_roots(const struct acpi_pci_root **out) { if (out) { *out=roots; } return finished && !failed ? root_count : 0; }
const char *acpi_routing_path(uint16_t node) { return node<node_count ? nodes[node].path : "?"; }
bool acpi_prt_lookup(uint16_t scope,uint8_t device,uint8_t function,uint8_t pin,struct pci_intx_route *out)
{
    if (!out || !finished || failed || device>31 || function>7 || pin>3) { return false; }
    for (unsigned int i=0;i<entry_count;++i) { struct prt *r=&entries[i]; if (r->scope==scope && r->device==device && (r->function==65535 || r->function==function) && r->pin==pin) { *out=r->route; return true; } } return false;
}
bool acpi_pci_child(uint16_t parent,uint8_t device,uint8_t function,uint16_t *out)
{
    bool found=false;
    for (unsigned int i=1;i<node_count;++i) {
        if (nodes[i].kind!=1 || nodes[i].parent!=parent || member((uint16_t)i,"_ADR")<0) { continue; }
        uint64_t adr; if (!number((uint16_t)i,"_ADR",0,&adr) || adr>0x1f0007) { continue; }
        if ((adr>>16)==device && (adr & 65535)==function) { if (found) { return false; } found=true; *out=(uint16_t)i; }
    }
    return found;
}
