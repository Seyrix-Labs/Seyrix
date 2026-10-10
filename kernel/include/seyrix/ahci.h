#ifndef SEYRIX_AHCI_H
#define SEYRIX_AHCI_H
#include <seyrix/block.h>
#include <seyrix/shutdown.h>
#define AHCI_CONTROLLERS 2u
#define AHCI_PORTS 32u
#define AHCI_TRANSFER 131072u
struct ahci_caps { uint32_t ports; unsigned int slots; bool address64; uint64_t length; };
struct ata_identity { uint64_t blocks,wwn; uint32_t sector_size; bool flush_ext,wwn_present; char model[41],serial[21]; };
struct ata_physical_predicates { bool model,serial,blocks,sector_size,flush_ext,wwn; };
struct ata_serial_comparison {
    size_t expected_length,observed_length,stop_index;
    bool input_present,nonempty,within_capacity,expected_nul,observed_nul,lengths_equal,match;
    bool stop_expected_nonzero,stop_bytes_equal;
};
struct ata_serial_comparison ata_serial_compare(const char *,const char [21]);
struct ata_physical_predicates ata_physical_write_predicates(const struct ata_identity *,const char *,bool,uint64_t);
bool ata_physical_predicates_match(struct ata_physical_predicates);
struct ahci_header { uint16_t flags,prdt_count; uint32_t transferred,table_low,table_high,reserved[4]; };
struct ahci_prdt { uint32_t low,high,reserved,count; };
struct ahci_table { uint8_t fis[64],atapi[16],reserved[48]; struct ahci_prdt prdt[1]; };
bool ahci_validate(uint32_t,uint32_t,uint32_t,uint64_t,struct ahci_caps *);
bool ata_identify_parse(const uint8_t *,struct ata_identity *);
bool ahci_build(struct ahci_header *,struct ahci_table *,uint64_t,uint64_t,size_t,bool,uint8_t,uint64_t,uint32_t);
bool ata_physical_write_target_valid(const struct ata_identity *,const char *,bool,uint64_t);
bool ahci_sata_present(uint32_t,uint32_t);
void ahci_init(void);
void ahci_authorization_report(void);
#ifdef SEYRIX_PHYSICAL_ACCEPTANCE
void ahci_physical_acceptance(void);
#endif
void ahci_tick(void);
struct shutdown_result ahci_shutdown(void);
void ahci_report(void);
void ahci_diagnostic_report(void);
#ifdef SEYRIX_STORAGE_IDENTITY
void ahci_identity_report(void);
#endif
#ifdef SEYRIX_PHYSICAL_WRITE
void ahci_physical_writetest(void);
#endif
#endif
