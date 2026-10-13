#include <seyrix/acpi.h>
#include <seyrix/ioapic.h>
/* Freestanding Windows DLL: no CRT, allocation or native hardware access. */
void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *to = d; const uint8_t *from = s;
    for (size_t i = 0; i < n; ++i) { to[i] = from[i]; } return d;
}
void *memset(void *d, int c, size_t n)
{
    uint8_t *p = d; for (size_t i = 0; i < n; ++i) { p[i] = (uint8_t)c; } return d;
}
static uint8_t memory[16384];
static void put32(uint8_t *p, uint32_t v)
{
    for (unsigned int i = 0; i < 4; ++i) { p[i] = (uint8_t)(v >> (i*8)); }
}
static void put64(uint8_t *p, uint64_t v) { put32(p,(uint32_t)v); put32(p+4,(uint32_t)(v >> 32)); }
static void sum(uint8_t *p, size_t n, size_t at)
{
    p[at] = 0; uint8_t value = 0;
    for (size_t i = 0; i < n; ++i) { value = (uint8_t)(value+p[i]); }
    p[at] = (uint8_t)(0-value);
}
static void header(uint8_t *p, const char *s, uint32_t n)
{
    memset(p,0,n); memcpy(p,s,4); put32(p+4,n); p[8] = 1;
}
static void fixture(void)
{
    memset(memory,0,sizeof(memory));
    uint8_t *r = memory+64, *x = memory+128, *m = memory+256, *c = memory+512;
    memcpy(r,"RSD PTR ",8); r[15] = 2; put32(r+16,768); put32(r+20,36); put64(r+24,128);
    sum(r,20,8); sum(r,36,32);
    header(x,"XSDT",52); put64(x+36,256); put64(x+44,512); sum(x,52,9);
    header(m,"APIC",66); put32(m+36,0xfee00000); put32(m+40,1);
    m[44] = 1; m[45] = 12; m[46] = 3; put32(m+48,0xfec00000); put32(m+52,0);
    m[56] = 2; m[57] = 10; m[59] = 0; put32(m+60,2); sum(m,66,9);
    header(c,"MCFG",60); put64(c+44,0xe0000000); c[55] = 255; sum(c,60,9);
    header(memory+768,"RSDT",44); put32(memory+804,256); put32(memory+808,512); sum(memory+768,44,9);
}
static const uint8_t *map(uint64_t physical, size_t n, void *context)
{
    (void)context;
    if (physical >= sizeof(memory) || n > sizeof(memory)-physical) { return 0; }
    return memory+physical;
}
static bool unchanged(const struct acpi_platform *a, const struct acpi_platform *b)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (size_t i = 0; i < sizeof(*a); ++i) { if (x[i] != y[i]) { return false; } } return true;
}
#define CHECK(c) do { if (!(c)) { return __LINE__; } } while (0)
#define REJECT() do { CHECK(!acpi_discover(64,map,0,&p)); CHECK(unchanged(&p,&saved)); } while (0)
__declspec(dllexport) int validate_all(void)
{
    struct ioapic_info chips[2] = {{0xfec00000,0,0x11,24,0},{0xfec01000,32,0x11,24,1}};
    unsigned int chip, entry;
    CHECK(ioapic_ranges_valid(chips,2));
    CHECK(ioapic_find_gsi(chips,2,33,&chip,&entry) && chip == 1 && entry == 1);
    CHECK(!ioapic_find_gsi(chips,2,24,&chip,&entry));
    CHECK(!ioapic_find_gsi(chips,2,UINT32_MAX,&chip,&entry));
    chips[1].gsi_base = 23; CHECK(!ioapic_ranges_valid(chips,2));
    chips[1].gsi_base = UINT32_MAX; CHECK(!ioapic_ranges_valid(chips,2));
    chips[1].gsi_base = 32; chips[1].entries = 121; CHECK(!ioapic_ranges_valid(chips,2));
    chips[1].entries = 0; CHECK(!ioapic_ranges_valid(chips,2));
    chips[1].entries = 24; chips[1].address = 0xfec00000; CHECK(!ioapic_ranges_valid(chips,2));
    CHECK(!ioapic_ranges_valid(chips,ACPI_MAX_IOAPICS+1));
    struct acpi_platform p = {0};
    fixture(); CHECK(acpi_discover(64,map,0,&p));
    CHECK(p.has_madt && p.has_mcfg && p.used_xsdt && p.pic_present);
    CHECK(p.ioapic_count == 1 && p.ioapics[0].address == 0xfec00000 && p.ioapics[0].id == 3);
    CHECK(p.isa[0].present && p.isa[0].gsi == 2 && !p.isa[0].active_low && !p.isa[0].level);
    CHECK(p.ecam_count == 1 && p.ecam[0].base == 0xe0000000 && p.ecam[0].last_bus == 255);
    struct acpi_platform saved = p;
    fixture(); memory[64] ^= 1; REJECT();
    fixture(); memory[64+8] ^= 1; REJECT();
    fixture(); memory[64+32] ^= 1; REJECT();
    fixture(); put32(memory+64+20,35); sum(memory+64,36,32); REJECT();
    fixture(); put64(memory+64+24,UINT64_MAX-10); sum(memory+64,36,32); REJECT();
    fixture(); memory[128+9] ^= 1; REJECT();
    fixture(); put32(memory+128+4,51); sum(memory+128,51,9); REJECT();
    fixture(); put64(memory+128+44,256); sum(memory+128,52,9); REJECT();
    fixture(); put64(memory+128+36,128); sum(memory+128,52,9); REJECT();
    fixture(); put64(memory+128+36,sizeof(memory)-20); sum(memory+128,52,9); REJECT();
    fixture(); put32(memory+256+4,45); sum(memory+256,45,9); REJECT();
    fixture(); memory[256+45] = 11; sum(memory+256,66,9); REJECT();
    fixture(); memory[256+45] = 0; sum(memory+256,66,9); REJECT();
    fixture(); put32(memory+256+48,0xfec00001); sum(memory+256,66,9); REJECT();
    fixture(); memory[256+58] = 1; sum(memory+256,66,9); REJECT();
    fixture(); memory[256+59] = 16; sum(memory+256,66,9); REJECT();
    fixture(); memory[256+64] = 2; sum(memory+256,66,9); REJECT();
    fixture(); memory[256+64] = 8; sum(memory+256,66,9); REJECT();
    fixture(); memcpy(memory+256+66,memory+256+56,10); put32(memory+256+4,76); sum(memory+256,76,9); REJECT();
    fixture(); memory[256+64] = 15; sum(memory+256,66,9);
    CHECK(acpi_discover(64,map,0,&p)); CHECK(p.isa[0].active_low && p.isa[0].level); p = saved;
    fixture(); put32(memory+512+4,59); sum(memory+512,59,9); REJECT();
    fixture(); memory[512+36] = 1; sum(memory+512,60,9); REJECT();
    fixture(); put64(memory+512+44,UINT64_MAX-0xfffff); sum(memory+512,60,9); REJECT();
    fixture(); memory[512+54] = 2; memory[512+55] = 1; sum(memory+512,60,9); REJECT();
    fixture(); memory[512+56] = 1; sum(memory+512,60,9); REJECT();
    fixture(); memcpy(memory+512+60,memory+512+44,16); put32(memory+512+4,76); sum(memory+512,76,9); REJECT();
    fixture(); memory[512+52] = 2; memory[512+54] = 64; memory[512+55] = 127; sum(memory+512,60,9);
    CHECK(acpi_discover(64,map,0,&p)); CHECK(p.ecam[0].segment == 2 && p.ecam[0].first_bus == 64); p = saved;
    fixture(); put64(memory+64+24,0); sum(memory+64,36,32);
    CHECK(acpi_discover(64,map,0,&p) && !p.used_xsdt); p = saved;
    fixture(); memory[64+15] = 0; sum(memory+64,20,8);
    CHECK(acpi_discover(64,map,0,&p) && !p.used_xsdt); p = saved;
    fixture(); memory[64+15] = 1; sum(memory+64,20,8); REJECT();
    fixture(); CHECK(!acpi_parse_madt(memory+256,43,&p)); CHECK(unchanged(&p,&saved));
    CHECK(!acpi_discover(0,map,0,&p)); CHECK(!acpi_discover(64,0,0,&p));
    CHECK(!acpi_discover(64,map,0,0));
    fixture(); header(memory+4093,"TEST",8192); sum(memory+4093,8192,9);
    put64(memory+128+44,4093); sum(memory+128,52,9);
    CHECK(acpi_discover(64,map,0,&p)); /* Unaligned, page-spanning SDT. */
    return 0;
}

/* Audit F06-F08: malformed GAS must reject without undefined shifts, static
 * S5 integers must stay inside their package, and zero extended addresses
 * must not replace valid legacy PM1 registers. */
__declspec(dllexport) int validate_hardening(void)
{
    uint8_t f[244]; struct acpi_platform p;
    for(unsigned int access=4;access<256;++access) {
        header(f,"FACP",sizeof(f)); f[89]=2;
        f[116]=1;f[117]=8;f[119]=(uint8_t)access;put64(f+120,0xcf9);
        f[172]=1;f[173]=16;f[175]=(uint8_t)access;put64(f+176,0x404);
        sum(f,sizeof(f),9); p=(struct acpi_platform){0};
        CHECK(acpi_parse_fadt(f,sizeof(f),&p) && !p.has_reset && !p.pm1a.address);
    }
    header(f,"FACP",sizeof(f)); f[89]=2; put32(f+64,0x404);put32(f+68,0x408);
    f[172]=f[184]=1;f[173]=f[185]=16;f[175]=f[187]=2;
    sum(f,sizeof(f),9);p=(struct acpi_platform){0};
    CHECK(acpi_parse_fadt(f,sizeof(f),&p) && p.pm1a.address==0x404 && p.has_pm1b && p.pm1b.address==0x408);
    put64(f+176,0x504);put64(f+188,0x508);sum(f,sizeof(f),9);p=(struct acpi_platform){0};
    CHECK(acpi_parse_fadt(f,sizeof(f),&p) && p.pm1a.address==0x504 && p.pm1b.address==0x508);
    const uint8_t good[]={8,'_','S','5','_',0x12,6,2,0x0a,5,0x0a,6};
    uint8_t a=99,b=99;CHECK(acpi_parse_s5(good,sizeof(good),&a,&b) && a==5 && b==6);
    uint8_t malformed[sizeof(good)]; memcpy(malformed,good,sizeof(good));malformed[6]=2;
    a=b=99;CHECK(!acpi_parse_s5(malformed,sizeof(malformed),&a,&b) && a==99 && b==99);
    memcpy(malformed,good,sizeof(good));malformed[6]=5;CHECK(!acpi_parse_s5(malformed,sizeof(malformed),&a,&b));
    memcpy(malformed,good,sizeof(good));malformed[7]=3;CHECK(!acpi_parse_s5(malformed,sizeof(malformed),&a,&b));
    for(size_t n=0;n<sizeof(good);++n) { CHECK(!acpi_parse_s5(good,n,&a,&b)); }
    const uint8_t extended[]={8,'_','S','5','_',0x12,0x47,0,2,0x0a,5,0x0a,6};
    CHECK(acpi_parse_s5(extended,sizeof(extended),&a,&b) && a==5 && b==6);
    /* Non-minimal but legal lengths, and every reserved-bit combination. */
    for (unsigned int follow=1;follow<=3;++follow) {
        uint8_t package[15]={8,'_','S','5','_',0x12};
        package[6]=(uint8_t)((follow<<6)|(6+follow));
        unsigned int body=7+follow;
        package[body]=2;package[body+1]=0x0a;package[body+2]=5;
        package[body+3]=0x0a;package[body+4]=6;
        CHECK(acpi_parse_s5(package,12+follow,&a,&b) && a==5 && b==6);
        for (unsigned int reserved=1;reserved<=3;++reserved) {
            package[6]=(uint8_t)((follow<<6)|(reserved<<4)|(6+follow));
            a=b=99;
            CHECK(!acpi_parse_s5(package,12+follow,&a,&b) && a==99 && b==99);
        }
    }
    const uint8_t extra[]={8,'_','S','5','_',0x12,6,4,1,1,0,0};
    CHECK(acpi_parse_s5(extra,sizeof(extra),&a,&b) && a==1 && b==1);
    return 0;
}
