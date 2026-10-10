#ifndef SEYRIX_ACPI_H
#define SEYRIX_ACPI_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define ACPI_MAX_IOAPICS 8
#define ACPI_MAX_ECAM 16
#define ACPI_MAX_TABLE_SIZE (1024u * 1024u)
struct acpi_ioapic { uint32_t address, gsi_base; uint8_t id; };
struct acpi_override { uint32_t gsi; bool present, active_low, level; };
struct acpi_ecam { uint64_t base; uint16_t segment; uint8_t first_bus, last_bus; };
struct acpi_gas { uint8_t space, width, offset, access; uint64_t address; };
struct acpi_platform {
    uint64_t dsdt_address, ssdt_addresses[16];
    unsigned int ssdt_count;
    uint64_t rsdp_address, root_address;
    uint64_t lapic_address;
    uint8_t revision, fadt_revision, pm1_length, reset_value, s5_a, s5_b;
    bool pic_present, has_madt, has_mcfg, used_xsdt, has_fadt, has_reset, has_s5, has_pm1b;
    struct acpi_gas reset, pm1a, pm1b;
    unsigned int ioapic_count, ecam_count;
    struct acpi_ioapic ioapics[ACPI_MAX_IOAPICS];
    struct acpi_override isa[16];
    struct acpi_ecam ecam[ACPI_MAX_ECAM];
};
/* Mapper must validate the entire physical range before returning an immutable
 * readable view. Views must remain valid until discovery returns. No allocation
 * or hardware writes here. Output remains unchanged on any failure. */
typedef const uint8_t *(*acpi_map)(uint64_t physical, size_t length, void *context);
bool acpi_discover(uint64_t rsdp, acpi_map map, void *context, struct acpi_platform *out);
bool acpi_parse_madt(const uint8_t *table, size_t available, struct acpi_platform *out);
bool acpi_parse_mcfg(const uint8_t *table, size_t available, struct acpi_platform *out);
bool acpi_parse_fadt(const uint8_t *table, size_t available, struct acpi_platform *out);
bool acpi_parse_s5(const uint8_t *aml, size_t length, uint8_t *a, uint8_t *b);
/* Boot discovery is optional. NULL means absent, inaccessible or invalid ACPI. */
void acpi_init(uint64_t rsdp);
const struct acpi_platform *acpi_get_platform(void);
#endif
