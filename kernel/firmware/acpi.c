#include <seyrix/acpi.h>
/* Byte access avoids firmware alignment assumptions and packed-struct aliases. */
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p) | (uint32_t)u16(p+2) << 16; }
static uint64_t u64(const uint8_t *p) { return (uint64_t)u32(p) | (uint64_t)u32(p+4) << 32; }
static bool signature(const uint8_t *p, const char *s, size_t n)
{
    for (size_t i = 0; i < n; ++i) { if (p[i] != (uint8_t)s[i]) { return false; } }
    return true;
}
static bool checksum(const uint8_t *p, size_t n)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < n; ++i) { sum = (uint8_t)(sum+p[i]); }
    return sum == 0;
}
static bool header(const uint8_t *p, size_t available, const char *sig, uint32_t minimum, uint32_t *length)
{
    if (!p || available < 36 || !signature(p,sig,4)) { return false; }
    *length = u32(p+4);
    return *length >= minimum && *length <= available && *length <= ACPI_MAX_TABLE_SIZE && checksum(p,*length);
}
static bool flags_valid(uint16_t flags)
{
    return !(flags & ~15u) && (flags & 3) != 2 && ((flags >> 2) & 3) != 2;
}
static bool gas(const uint8_t *p, struct acpi_gas *out, bool reset)
{
    struct acpi_gas g={p[0],p[1],p[2],p[3],u64(p+4)};
    if (g.access > 3) { return false; }
    unsigned int bytes=g.access ? 1u << (g.access-1) : (g.width+7u)/8u;
    if ((g.space!=0 && g.space!=1) || !g.address || g.offset ||
        (g.access>3) || (bytes!=1 && bytes!=2 && bytes!=4) || !g.width ||
        g.width>bytes*8u || (reset && (g.width!=8 || (g.access!=0 && g.access!=1) || bytes!=1)) ||
        (g.space==1 && (g.address>UINT16_MAX || g.address+bytes-1>UINT16_MAX)) ||
        (g.space==0 && (g.address>UINT64_MAX-bytes || (g.address&4095u)+bytes>4096u))) { return false; }
    *out=g; return true;
}
static bool gas_value(struct acpi_gas g,struct acpi_gas *out,bool reset)
{
    if (g.access > 3) { return false; }
    unsigned int bytes=g.access ? 1u << (g.access-1) : (g.width+7u)/8u;
    if ((g.space!=0 && g.space!=1) || !g.address || g.offset ||
        (g.access>3) || (bytes!=1 && bytes!=2 && bytes!=4) || !g.width ||
        g.width>bytes*8u || (reset && (g.width!=8 || (g.access!=0 && g.access!=1) || bytes!=1)) ||
        (g.space==1 && (g.address>UINT16_MAX || g.address+bytes-1>UINT16_MAX)) ||
        (g.space==0 && (g.address>UINT64_MAX-bytes || (g.address&4095u)+bytes>4096u))) { return false; }
    *out=g; return true;
}
bool acpi_parse_fadt(const uint8_t *p,size_t available,struct acpi_platform *out)
{
    uint32_t length;
    if (!out || !header(p,available,"FACP",116,&length)) { return false; }
    struct acpi_platform r=*out; if (r.has_fadt) { return false; }
    r.fadt_revision=p[8]; r.dsdt_address=u32(p+40); r.pm1_length=p[89];
    if (length>=148 && u64(p+140)) { r.dsdt_address=u64(p+140); }
    struct acpi_gas a={1,(uint8_t)(r.pm1_length*8u),0,r.pm1_length==2 ? 2 : 0,u32(p+64)};
    struct acpi_gas b={1,(uint8_t)(r.pm1_length*8u),0,r.pm1_length==2 ? 2 : 0,u32(p+68)};
    if (length>=184 && u64(p+176)) { const uint8_t *x=p+172; a=(struct acpi_gas){x[0],x[1],x[2],x[3],u64(x+4)}; }
    if (length>=196 && u64(p+188)) { const uint8_t *x=p+184; b=(struct acpi_gas){x[0],x[1],x[2],x[3],u64(x+4)}; }
    if (r.pm1_length==2 && gas_value(a,&r.pm1a,false)) {
        if (b.address && gas_value(b,&r.pm1b,false)) { r.has_pm1b=true; }
    }
    if (length>=129 && gas(p+116,&r.reset,true)) { r.reset_value=p[128]; r.has_reset=true; }
    r.has_fadt=true; *out=r; return true;
}
static bool aml_int(const uint8_t *p,size_t n,size_t *used,uint64_t *v)
{
    if (!n) return false;
    if (p[0]==0x00 || p[0]==0x01 || p[0]==0xff) { *v=p[0]==0xff ? UINT64_MAX : p[0]; *used=1; return true; }
    unsigned int bytes=p[0]==0x0a?1:p[0]==0x0b?2:p[0]==0x0c?4:p[0]==0x0e?8:0;
    if (!bytes || n<bytes+1) return false; *v=0; for(unsigned int i=0;i<bytes;++i)*v|=(uint64_t)p[i+1]<<(i*8); *used=bytes+1; return true;
}
bool acpi_parse_s5(const uint8_t *p,size_t n,uint8_t *a,uint8_t *b)
{
    if (!p || !a || !b) return false;
    for(size_t i=0;i+7<n;++i) if(p[i]==0x08 && p[i+1]=='_'&&p[i+2]=='S'&&p[i+3]=='5'&&p[i+4]=='_'&&p[i+5]==0x12) {
        size_t at=i+6; uint8_t lead=p[at++],follow=lead>>6; if(follow>3 || at+follow>=n) return false;
        if (follow && (lead & 0x30)) { return false; }
        size_t pkg=lead&0x3f; if(follow) { pkg=lead&15; for(unsigned int j=0;j<follow;++j) pkg|=(size_t)p[at++]<<(4+8*j); }
        if(pkg<follow+2 || at>=n || pkg>n-(i+6)) { return false; }
        size_t end=i+6+pkg; unsigned int elements=p[at++];
        if(elements<2) { return false; }
        size_t used; uint64_t x,y;
        if(!aml_int(p+at,end-at,&used,&x)) { return false; } at+=used;
        if(!aml_int(p+at,end-at,&used,&y) || x>7 || y>7) { return false; } at+=used;
        /* Unsupported expressions and truncated trailing elements fail closed. */
        for(unsigned int j=2;j<elements;++j) {
            uint64_t ignored; if(!aml_int(p+at,end-at,&used,&ignored)) { return false; } at+=used;
        }
        if(at!=end) { return false; }
        *a=(uint8_t)x;*b=(uint8_t)y;return true;
    }
    return false;
}
bool acpi_parse_madt(const uint8_t *p, size_t available, struct acpi_platform *out)
{
    uint32_t length;
    if (!out || !header(p,available,"APIC",44,&length)) { return false; }
    struct acpi_platform result = *out;
    if (result.has_madt) { return false; }
    result.lapic_address = u32(p+36); result.pic_present = (u32(p+40) & 1) != 0;
    bool lapic_override = false;
    for (size_t at = 44; at < length;) {
        if (length-at < 2) { return false; }
        const uint8_t *e = p+at; unsigned int n = e[1];
        if (n < 2 || n > length-at) { return false; }
        /* Reject truncated known entries; unknown types are skipped by length. */
        if ((e[0] == 0 && n != 8) || (e[0] == 1 && n != 12) ||
            (e[0] == 2 && n != 10) || (e[0] == 3 && n != 8) ||
            (e[0] == 4 && n != 6) || (e[0] == 5 && n != 12) ||
            (e[0] == 9 && n != 16) || (e[0] == 10 && n != 12)) { return false; }
        if (e[0] == 1) {
            uint32_t address = u32(e+4), gsi = u32(e+8);
            /* IOREGSEL/IOWIN must fit one mapped page; bases need not be
             * page aligned (the architectural window is 0x20 bytes). */
            if (result.ioapic_count == ACPI_MAX_IOAPICS || !address ||
                (address & 31) || (address & 4095) > 4096-32 || e[3]) { return false; }
            for (unsigned int i = 0; i < result.ioapic_count; ++i) {
                const struct acpi_ioapic *prior = &result.ioapics[i];
                if (prior->id == e[2] || prior->address == address || prior->gsi_base == gsi) { return false; }
            }
            result.ioapics[result.ioapic_count++] = (struct acpi_ioapic){address,gsi,e[2]};
        } else if (e[0] == 2) {
            uint16_t flags = u16(e+8); unsigned int source = e[3]; uint32_t gsi = u32(e+4);
            if (e[2] || source >= 16 || result.isa[source].present || !flags_valid(flags)) { return false; }
            for (unsigned int i = 0; i < 16; ++i) {
                if (result.isa[i].present && result.isa[i].gsi == gsi) { return false; }
            }
            result.isa[source] = (struct acpi_override){gsi,true,(flags & 3) == 3,((flags >> 2) & 3) == 3};
        } else if (e[0] == 5) {
            if (lapic_override || u16(e+2)) { return false; }
            result.lapic_address = u64(e+4); lapic_override = true;
        } else if ((e[0] == 3 && !flags_valid(u16(e+2))) ||
                   (e[0] == 4 && (!flags_valid(u16(e+3)) || e[5] > 1)) ||
                   (e[0] == 10 && (!flags_valid(u16(e+2)) || e[8] > 1 || e[9] || e[10] || e[11]))) { return false; }
        at += n;
    }
    if (!result.lapic_address || (result.lapic_address & 4095) ||
        result.lapic_address > UINT64_C(0x000ffffffffff000)) { return false; }
    result.has_madt = true; *out = result; return true;
}
bool acpi_parse_mcfg(const uint8_t *p, size_t available, struct acpi_platform *out)
{
    uint32_t length;
    if (!out || !header(p,available,"MCFG",44,&length) || ((length-44) & 15) || length == 44 || u64(p+36)) { return false; }
    struct acpi_platform result = *out;
    if (result.has_mcfg) { return false; }
    for (size_t at = 44; at < length; at += 16) {
        const uint8_t *e = p+at;
        struct acpi_ecam region = {u64(e),u16(e+8),e[10],e[11]};
        /* Base addresses bus zero, including when the allocation starts later.
         * Require the full last-bus range to fit the x86 physical address limit. */
        uint64_t end_offset = ((uint64_t)region.last_bus+1) << 20;
        if (!region.base || (region.base & ((UINT64_C(1) << 20)-1)) ||
            region.first_bus > region.last_bus || u32(e+12) ||
            region.base > UINT64_C(0x0010000000000000)-end_offset ||
            result.ecam_count == ACPI_MAX_ECAM) { return false; }
        uint64_t start = region.base+((uint64_t)region.first_bus << 20), end = region.base+end_offset;
        for (unsigned int i = 0; i < result.ecam_count; ++i) {
            const struct acpi_ecam *prior = &result.ecam[i];
            uint64_t ps = prior->base+((uint64_t)prior->first_bus << 20);
            uint64_t pe = prior->base+(((uint64_t)prior->last_bus+1) << 20);
            if ((start < pe && ps < end) || (region.segment == prior->segment &&
                region.first_bus <= prior->last_bus && prior->first_bus <= region.last_bus)) { return false; }
        }
        result.ecam[result.ecam_count++] = region;
    }
    result.has_mcfg = true; *out = result; return true;
}
static const uint8_t *mapped(acpi_map map, void *context, uint64_t physical, size_t n)
{
    if (!physical || !n || physical > UINT64_MAX-n) { return 0; }
    return map(physical,n,context);
}
static const uint8_t *table(acpi_map map, void *context, uint64_t physical, uint32_t *length)
{
    const uint8_t *p = mapped(map,context,physical,36);
    if (!p) { return 0; }
    *length = u32(p+4);
    if (*length < 36 || *length > ACPI_MAX_TABLE_SIZE) { return 0; }
    p = mapped(map,context,physical,*length);
    return p && checksum(p,*length) ? p : 0;
}
bool acpi_discover(uint64_t physical, acpi_map map, void *context, struct acpi_platform *out)
{
    if (!map || !out) { return false; }
    const uint8_t *p = mapped(map,context,physical,20);
    if (!p || !signature(p,"RSD PTR ",8) || !checksum(p,20)) { return false; }
    uint8_t revision = p[15]; uint64_t root = u32(p+16); bool xsdt = false;
    if (revision >= 2) {
        p = mapped(map,context,physical,36);
        if (!p) { return false; }
        uint32_t n = u32(p+20);
        if (n < 36 || n > 4096) { return false; }
        p = mapped(map,context,physical,n);
        if (!p || !checksum(p,n)) { return false; }
        if (u64(p+24)) { root = u64(p+24); xsdt = true; }
    } else if (revision != 0) { return false; }
    uint32_t length; p = table(map,context,root,&length);
    unsigned int stride = xsdt ? 8 : 4;
    if (!p || !signature(p,xsdt ? "XSDT" : "RSDT",4) || (length-36) % stride ||
        (length-36)/stride > 256) { return false; }
    struct acpi_platform result = {0}; result.used_xsdt = xsdt; result.revision=revision;
    result.rsdp_address = physical; result.root_address = root;
    uint64_t seen[256]; unsigned int count = 0; bool found_fadt=false;
    for (size_t at = 36; at < length; at += stride) {
        uint64_t child = xsdt ? u64(p+at) : u32(p+at);
        if (child == root || child == physical) { return false; }
        for (unsigned int i = 0; i < count; ++i) { if (seen[i] == child) { return false; } }
        seen[count++] = child;
        uint32_t child_length; const uint8_t *t = table(map,context,child,&child_length);
        if (!t) { return false; }
        if (signature(t,"APIC",4) && !acpi_parse_madt(t,child_length,&result)) { return false; }
        if (signature(t,"MCFG",4) && !acpi_parse_mcfg(t,child_length,&result)) { return false; }
        if (signature(t,"SSDT",4)) {
            if (result.ssdt_count==16) { return false; }
            result.ssdt_addresses[result.ssdt_count++]=child;
        }
        if (signature(t,"FACP",4)) {
            if (found_fadt || !acpi_parse_fadt(t,child_length,&result)) { return false; } found_fadt=true;
        }
    }
    *out = result; return true;
}
