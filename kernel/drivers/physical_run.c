#include <seyrix/physical_run.h>
#include <seyrix/physical_acceptance.h>
#include <seyrix/memory.h>
_Static_assert(sizeof(struct run_record)==208 && offsetof(struct run_record,payload)==144 && offsetof(struct run_record,seal)==176,"canonical record encoding");
static uint32_t rotate(uint32_t x,unsigned int n) { return (x>>n)|(x<<(32-n)); }
static void compress(struct run_sha *s,const uint8_t *p)
{
    static const uint32_t k[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t w[64];
    for (unsigned int i=0;i<16;++i) { w[i]=((uint32_t)p[4*i]<<24)|((uint32_t)p[4*i+1]<<16)|((uint32_t)p[4*i+2]<<8)|p[4*i+3]; }
    for (unsigned int i=16;i<64;++i) { uint32_t a=w[i-15],b=w[i-2]; w[i]=w[i-16]+(rotate(a,7)^rotate(a,18)^(a>>3))+w[i-7]+(rotate(b,17)^rotate(b,19)^(b>>10)); }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for (unsigned int i=0;i<64;++i) {
        uint32_t x=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i];
        uint32_t y=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
        h=g;g=f;f=e;e=d+x;d=c;c=b;b=a;a=x+y;
    }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
void run_sha_init(struct run_sha *s)
{ *s=(struct run_sha){.h={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}}; }
void run_sha_update(struct run_sha *s,const void *v,size_t n)
{
    const uint8_t *p=v;s->length+=n;
    while (n) { size_t z=64-s->used;if (z>n) { z=n; }memcpy(s->buffer+s->used,p,z);s->used+=z;p+=z;n-=z;if (s->used==64) { compress(s,s->buffer);s->used=0; } }
}
void run_sha_finish(struct run_sha *s,uint8_t out[32])
{
    uint64_t bits=s->length*8;s->buffer[s->used++]=0x80;
    if (s->used>56) { memset(s->buffer+s->used,0,64-s->used);compress(s,s->buffer);s->used=0; }
    memset(s->buffer+s->used,0,56-s->used);
    for (unsigned int i=0;i<8;++i) { s->buffer[63-i]=(uint8_t)(bits>>(8*i)); }
    compress(s,s->buffer);for (unsigned int i=0;i<32;++i) { out[i]=(uint8_t)(s->h[i/4]>>(24-8*(i%4))); }
}
void run_hash(const void *v,size_t n,uint8_t out[32]) { struct run_sha s;run_sha_init(&s);run_sha_update(&s,v,n);run_sha_finish(&s,out); }
bool run_hex_parse(const char *s,size_t n,uint8_t *out,size_t z)
{
    if (!s || !out || z>SIZE_MAX/2 || n!=z*2) { return false; }
    for (size_t i=0;i<n;++i) { uint8_t c=(uint8_t)s[i],b;if (c>='0' && c<='9') { b=c-'0'; }else if (c>='a' && c<='f') { b=c-'a'+10; }else { return false; }if (!(i&1)) { out[i/2]=(uint8_t)(b<<4); }else { out[i/2]|=b; } }
    return true;
}
void run_hex_print(const uint8_t *p,size_t n,char *out) { for (size_t i=0;i<n;++i) { out[2*i]="0123456789abcdef"[p[i]>>4];out[2*i+1]="0123456789abcdef"[p[i]&15]; }out[2*n]=0; }
static bool nonzero(const uint8_t *p,size_t n) { uint8_t x=0;for (size_t i=0;i<n;++i) { x|=p[i]; }return x!=0; }
void run_identity_hash(uint16_t vendor,uint16_t device,uint32_t ports,uint8_t out[32])
{
    static const char profile[]=ACCEPTANCE_BUILD ":" ACCEPTANCE_TEST ":" ACCEPTANCE_MODEL ":" ACCEPTANCE_SERIAL ":" ACCEPTANCE_CONTROLLER ":4:WWN-absent:468862128:512:468861000:8:" ACCEPTANCE_RESERVATION;
    uint8_t ids[8]={(uint8_t)vendor,(uint8_t)(vendor>>8),(uint8_t)device,(uint8_t)(device>>8),(uint8_t)ports,(uint8_t)(ports>>8),(uint8_t)(ports>>16),(uint8_t)(ports>>24)};
    struct run_sha s;run_sha_init(&s);run_sha_update(&s,profile,sizeof(profile)-1);run_sha_update(&s,ids,sizeof(ids));run_sha_finish(&s,out);
}
static void record_token(const struct run_record *r,uint8_t out[32])
{
    static const char domain[]="SEYRIX-4K-APPROVAL-v1:" ACCEPTANCE_BUILD ":" ACCEPTANCE_TEST ":" ACCEPTANCE_RESERVATION;
    struct run_sha s;run_sha_init(&s);run_sha_update(&s,domain,sizeof(domain)-1);run_sha_update(&s,r,144);run_sha_finish(&s,out);
}
void run_record_pattern(const struct run_record *r,uint8_t out[4096])
{
    static const char domain[]="SEYRIX-4K-PAYLOAD-v1:";
    uint8_t token[32],digest[32];record_token(r,token);
    for (unsigned int block=0;block<64;++block) {
        uint8_t index[4]={(uint8_t)block,(uint8_t)(block>>8),(uint8_t)(block>>16),(uint8_t)(block>>24)};
        struct run_sha s;run_sha_init(&s);run_sha_update(&s,domain,sizeof(domain)-1);run_sha_update(&s,token,32);run_sha_update(&s,index,4);run_sha_finish(&s,digest);
        for (unsigned int i=0;i<32;++i) { out[64*block+2*i]=(uint8_t)"0123456789abcdef"[digest[i]>>4];out[64*block+2*i+1]=(uint8_t)"0123456789abcdef"[digest[i]&15]; }
    }
}
static void record_seal(const struct run_record *r,uint8_t out[32])
{
    static const char domain[]="SEYRIX-4K-SUCCESS-v1:" ACCEPTANCE_BUILD ":" ACCEPTANCE_TEST;
    struct run_sha s;run_sha_init(&s);run_sha_update(&s,domain,sizeof(domain)-1);run_sha_update(&s,r,176);run_sha_finish(&s,out);
}
bool run_record_verify(const struct run_record *r,const uint8_t boot[16],const uint8_t id[32],const uint8_t layout[32],const uint8_t actual[4096])
{
    uint8_t seal[32],payload[32],expected[4096];
    if (!r || !boot || !id || !layout || !actual || !nonzero(r->nonce,16) || !nonzero(r->image,32) || !nonzero(r->identity,32) || !nonzero(r->layout,32) || !nonzero(r->baseline,32) || !nonzero(boot,16) || !memcmp(r->nonce,boot,16) || memcmp(r->identity,id,32) || memcmp(r->layout,layout,32)) { return false; }
    record_seal(r,seal);if (memcmp(seal,r->seal,32)) { return false; }
    run_record_pattern(r,expected);run_hash(expected,4096,payload);
    return !memcmp(payload,r->payload,32) && !memcmp(actual,expected,4096);
}
#ifndef SEYRIX_4K_RUNBOUND_VERIFY
static struct { struct run_record record;uint8_t token[32];struct block_device *target;uint64_t id,start,ttl;unsigned int phase;bool begun,write_submit,flush_submit,read_submit; } session;
enum { CLEAR=1,OWNED,APPROVED,WRITING,FLUSH_READY,FLUSHING,READ_READY,READING,SUCCESS,FAILED };
static bool target_ok(struct block_device *d) { return d && d==session.target && d->id==session.id && !d->parent && !d->offline && d->references && d->blocks==ACCEPTANCE_BLOCKS && d->sector_size==512 && d->driver==BLOCK_DRIVER_AHCI; }
static bool fresh(uint64_t now) { return now>=session.start && now-session.start<session.ttl; }
void run_abort(void) { if (session.begun && session.phase!=SUCCESS) { session.phase=FAILED; } }
bool run_begin(struct block_device *d,const struct run_record *r,uint64_t now,uint64_t ttl)
{
    if (session.begun) { run_abort();return false; }
    if (!d || !r || !ttl || !nonzero(r->nonce,16) || !nonzero(r->image,32) || !nonzero(r->identity,32) || !nonzero(r->layout,32) || !nonzero(r->baseline,32)) { return false; }
    session.begun=true;session.target=d;session.id=d->id;session.record=*r;session.start=now;session.ttl=ttl;session.phase=CLEAR;
    if (!target_ok(d) || d->uncertain_write || d->outstanding_writes || d->sync_frozen) { run_abort();return false; }
    record_token(r,session.token);
    uint8_t pattern[4096];run_record_pattern(r,pattern);run_hash(pattern,4096,session.record.payload);return true;
}
void run_token(uint8_t out[32]) { memcpy(out,session.token,32); }
bool run_reserve(const uint8_t token[32],uint64_t now)
{ if (!token || session.phase!=CLEAR || !fresh(now) || memcmp(token,session.token,32)) { run_abort();return false; }session.phase=OWNED;return true; }
bool run_approve(const uint8_t token[32],uint64_t now)
{ if (!token || session.phase!=OWNED || !fresh(now) || memcmp(token,session.token,32)) { run_abort();return false; }session.phase=APPROVED;return true; }
bool run_authorized(struct block_device *d,uint64_t now) { return session.phase==APPROVED && target_ok(d) && !d->uncertain_write && !d->outstanding_writes && !d->sync_frozen && fresh(now); }
bool run_matches_clearance(const uint8_t id[32],const uint8_t layout[32],const uint8_t baseline[32],uint64_t now)
{ bool ok=id && layout && baseline && session.phase<=APPROVED && fresh(now) && !memcmp(id,session.record.identity,32) && !memcmp(layout,session.record.layout,32) && !memcmp(baseline,session.record.baseline,32);if (!ok) { run_abort(); }return ok; }
bool run_take_write(struct block_device *d,uint64_t l,uint32_t n,size_t z,uint64_t now)
{ if (!run_authorized(d,now) || l!=ACCEPTANCE_FIRST || n!=8 || z!=4096) { run_abort();return false; }session.phase=WRITING;return true; }
void run_write_result(enum block_result r) { session.phase=session.phase==WRITING && session.write_submit && r==BLOCK_OK ? FLUSH_READY : FAILED; }
bool run_take_flush(struct block_device *d) { if (session.phase!=FLUSH_READY || !target_ok(d)) { run_abort();return false; }session.phase=FLUSHING;return true; }
void run_flush_result(enum block_result r) { session.phase=session.phase==FLUSHING && session.flush_submit && r==BLOCK_OK ? READ_READY : FAILED; }
bool run_read_gate(struct block_device *d,uint64_t l,uint32_t n,size_t z)
{
    if (!session.begun) { return true; }
    if (session.phase<=APPROVED) { return target_ok(d); }
    if (session.phase!=READ_READY || !target_ok(d) || l!=ACCEPTANCE_FIRST || n!=8 || z!=4096) { run_abort();return false; }
    session.phase=READING;return true;
}
void run_read_result(enum block_result r,const void *p,size_t z)
{
    if (session.phase!=READING) { return; }
    uint8_t expected[4096];run_record_pattern(&session.record,expected);
    if (r!=BLOCK_OK || !p || z!=4096 || !session.read_submit || memcmp(p,expected,4096)) { run_abort();return; }
    record_seal(&session.record,session.record.seal);session.phase=SUCCESS;
}
bool run_submit_gate(struct block_device *d,uint8_t opcode)
{
    if (opcode==0xec) { return !session.begun || session.phase<=APPROVED; }
    if (opcode==0x25 && (!session.begun || session.phase<=APPROVED)) { return true; }
    if (!target_ok(d)) { run_abort();return false; }
    bool *used=0;
    if (opcode==0x35 && session.phase==WRITING) { used=&session.write_submit; }
    if (opcode==0xea && session.phase==FLUSHING) { used=&session.flush_submit; }
    if (opcode==0x25 && session.phase==READING) { used=&session.read_submit; }
    if (!used || *used) { run_abort();return false; }*used=true;return true;
}
bool run_active_pattern(uint8_t out[4096]) { if (!session.begun || session.phase==FAILED) { return false; }run_record_pattern(&session.record,out);return true; }
bool run_commit(struct run_record *out) { if (session.phase!=SUCCESS || !out) { return false; }*out=session.record;return true; }
#endif
