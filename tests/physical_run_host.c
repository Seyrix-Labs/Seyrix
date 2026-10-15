#include <seyrix/physical_run.h>
#include <seyrix/physical_acceptance.h>
#include <seyrix/memory.h>
#define CHECK(x) do { if (!(x)) { return __LINE__; } } while (0)
__declspec(dllexport) void run_host_hash(const void *p,size_t n,uint8_t *out) { run_hash(p,n,out); }
__declspec(dllexport) void run_host_pattern(const struct run_record *r,uint8_t *out) { run_record_pattern(r,out); }
__declspec(dllexport) int run_host_contract(unsigned int fault)
{
    struct block_device d={.id=1,.references=1,.blocks=ACCEPTANCE_BLOCKS,.sector_size=512,.driver=BLOCK_DRIVER_AHCI};
    struct block_device other=d;other.id=2;
    struct run_record r={0},commit;uint8_t token[32],wrong[32],pattern[4096],boot[16];
    memset(r.nonce,1,16);memset(r.image,2,32);memset(r.identity,3,32);memset(r.layout,4,32);memset(r.baseline,5,32);memset(boot,9,16);
    if (fault==12) { memset(r.nonce,0,16);CHECK(!run_begin(&d,&r,100,50));return 0; }
    if (fault==13) { memset(r.image,0,32);CHECK(!run_begin(&d,&r,100,50));return 0; }
    CHECK(run_begin(&d,&r,100,50));
    if (fault==20) { CHECK(!run_matches_clearance(r.identity,r.layout,r.baseline,150) && !run_authorized(&d,150));return 0; }
    run_token(token);memcpy(wrong,token,32);wrong[31]^=1;
    CHECK(!run_authorized(&d,100) && !run_commit(&commit));
    if (fault==1) { CHECK(!run_approve(token,101));return 0; }
    if (fault==2) { CHECK(!run_reserve(wrong,101));return 0; }
    if (fault==3) { CHECK(!run_reserve(token,150));return 0; }
    if (fault==18) { char hex[65];run_hex_print(token,32,hex);CHECK(run_hex_parse(hex,64,wrong,32));CHECK(!memcmp(token,wrong,32));hex[0]='G';CHECK(!run_hex_parse(hex,64,wrong,32));CHECK(!run_hex_parse(hex,63,wrong,32));return 0; }
    CHECK(run_reserve(token,101));
    if (fault==4) { CHECK(!run_approve(token,150));return 0; }
    if (fault==5) { r.baseline[0]^=1;CHECK(!run_matches_clearance(r.identity,r.layout,r.baseline,102));CHECK(!run_approve(token,103));return 0; }
    CHECK(run_approve(token,102));CHECK(run_authorized(&d,102));CHECK(!run_authorized(&other,102));
    if (fault==14) { CHECK(!run_take_write(&d,ACCEPTANCE_FIRST,8,4096,150));return 0; }
    if (fault==15) { ++d.id;CHECK(!run_authorized(&d,103));return 0; }
    if (fault==19) { CHECK(!run_begin(&d,&r,103,50) && !run_authorized(&d,104));return 0; }
    CHECK(run_matches_clearance(r.identity,r.layout,r.baseline,103));
    CHECK(run_take_write(&d,ACCEPTANCE_FIRST,8,4096,103));
    if (fault==6) { CHECK(!run_take_write(&d,ACCEPTANCE_FIRST,8,4096,104));CHECK(!run_take_flush(&d));return 0; }
    if (fault==17) { run_write_result(BLOCK_OK);CHECK(!run_take_flush(&d));return 0; }
    CHECK(run_submit_gate(&d,0x35));
    if (fault==10) { CHECK(!run_submit_gate(&d,0x35));run_write_result(BLOCK_OK);CHECK(!run_take_flush(&d));return 0; }
    run_write_result(fault==7 ? BLOCK_WRITE_UNKNOWN : BLOCK_OK);
    if (fault==7) { CHECK(!run_take_flush(&d) && !run_commit(&commit));return 0; }
    if (fault==16) { CHECK(!run_read_gate(&d,ACCEPTANCE_FIRST,8,4096));return 0; }
    CHECK(run_take_flush(&d));CHECK(run_submit_gate(&d,0xea));run_flush_result(fault==8 ? BLOCK_WRITE_UNKNOWN : BLOCK_OK);
    if (fault==8) { CHECK(!run_read_gate(&d,ACCEPTANCE_FIRST,8,4096) && !run_commit(&commit));return 0; }
    CHECK(run_read_gate(&d,ACCEPTANCE_FIRST,8,4096));CHECK(run_submit_gate(&d,0x25));CHECK(run_active_pattern(pattern));
    if (fault==9) { pattern[4095]^=1; }
    run_read_result(BLOCK_OK,pattern,4096);
    if (fault==9) { CHECK(!run_commit(&commit));return 0; }
    CHECK(run_commit(&commit));CHECK(run_record_verify(&commit,boot,r.identity,r.layout,pattern));
    CHECK(!run_record_verify(&commit,r.nonce,r.identity,r.layout,pattern));
    commit.image[0]^=1;CHECK(!run_record_verify(&commit,boot,r.identity,r.layout,pattern));commit.image[0]^=1;
    commit.seal[0]^=1;CHECK(!run_record_verify(&commit,boot,r.identity,r.layout,pattern));commit.seal[0]^=1;
    pattern[4095]^=1;CHECK(!run_record_verify(&commit,boot,r.identity,r.layout,pattern));
    CHECK(!run_take_write(&d,ACCEPTANCE_FIRST,8,4096,104));return 0;
}
