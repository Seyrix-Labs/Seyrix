#ifndef SEYRIX_AHCI_H
#define SEYRIX_AHCI_H
#include <seyrix/block.h>
#define AHCI_CONTROLLERS 2u
#define AHCI_PORTS 32u
#define AHCI_TRANSFER 131072u
struct ahci_caps { uint32_t ports; unsigned int slots; bool address64; uint64_t length; };
struct ata_identity { uint64_t blocks; uint32_t sector_size; char model[41],serial[21]; };
struct ahci_header { uint16_t flags,prdt_count; uint32_t transferred,table_low,table_high,reserved[4]; };
struct ahci_prdt { uint32_t low,high,reserved,count; };
struct ahci_table { uint8_t fis[64],atapi[16],reserved[48]; struct ahci_prdt prdt[1]; };
bool ahci_validate(uint32_t,uint32_t,uint32_t,uint64_t,struct ahci_caps *);
bool ata_identify_parse(const uint8_t *,struct ata_identity *);
bool ahci_build(struct ahci_header *,struct ahci_table *,uint64_t,uint64_t,size_t,bool,uint8_t,uint64_t,uint32_t);
bool ahci_sata_present(uint32_t,uint32_t);
void ahci_init(void);
void ahci_tick(void);
void ahci_shutdown(void);
void ahci_report(void);
void ahci_diagnostic_report(void);
#endif
