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
    struct acpi_platform result = {0}; result.used_xsdt = xsdt;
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
            if (child_length<44 || found_fadt) { return false; } found_fadt=true;
            result.dsdt_address=u32(t+40);
            if (child_length>=148 && u64(t+140)) { result.dsdt_address=u64(t+140); }
        }
    }
    *out = result; return true;
}
