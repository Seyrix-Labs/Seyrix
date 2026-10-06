#include <seyrix/ioapic.h>
bool ioapic_ranges_valid(const struct ioapic_info *info, unsigned int count)
{
    if (!info || !count || count > ACPI_MAX_IOAPICS) { return false; }
    for (unsigned int i = 0; i < count; ++i) {
        if (!info[i].address || (info[i].address & 31) || !info[i].entries ||
            info[i].entries > IOAPIC_MAX_ENTRIES || (uint64_t)info[i].gsi_base+info[i].entries > (UINT64_C(1) << 32)) { return false; }
        for (unsigned int j = 0; j < i; ++j) {
            if (info[i].id == info[j].id || info[i].address == info[j].address ||
                ((uint64_t)info[i].gsi_base < (uint64_t)info[j].gsi_base+info[j].entries &&
                (uint64_t)info[j].gsi_base < (uint64_t)info[i].gsi_base+info[i].entries)) { return false; }
        }
    }
    return true;
}
bool ioapic_find_gsi(const struct ioapic_info *info, unsigned int count, uint32_t gsi, unsigned int *chip, unsigned int *entry)
{
    if (!chip || !entry || !ioapic_ranges_valid(info,count)) { return false; }
    for (unsigned int i = 0; i < count; ++i) {
        if (gsi >= info[i].gsi_base && (uint64_t)gsi-info[i].gsi_base < info[i].entries) {
            *chip = i; *entry = gsi-info[i].gsi_base; return true;
        }
    }
    return false;
}
