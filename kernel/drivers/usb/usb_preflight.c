#include <seyrix/usb_preflight.h>
#include <seyrix/memory.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

static bool add_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (UINT64_MAX - a < b) { return false; }
    *out = a + b;
    return true;
}

bool usb_preflight_geometry(uint64_t logical_blocks, uint32_t sector_size, uint64_t *capacity_bytes)
{
    if (!capacity_bytes || !logical_blocks || (sector_size != 512 && sector_size != 4096) ||
        logical_blocks > UINT64_MAX / sector_size) { return false; }
    *capacity_bytes = logical_blocks * sector_size;
    return true;
}

static bool printable_field(const char *s, size_t length)
{
    bool non_space = false;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c && (c < 32 || c > 126)) { return false; }
        if (c && c != ' ') { non_space = true; }
    }
    return non_space;
}

bool usb_preflight_target_candidate(const struct usb_preflight_identity *identity)
{
    uint64_t exact = 0;
    return identity && identity->mass_storage && identity->bot_supported && identity->geometry_valid &&
        usb_preflight_geometry(identity->logical_blocks, identity->logical_sector_size, &exact) &&
        exact == identity->capacity_bytes && exact == USB_PREFLIGHT_EXPECTED_BYTES &&
        identity->logical_blocks == USB_PREFLIGHT_EXPECTED_BLOCKS &&
        identity->logical_sector_size == USB_PREFLIGHT_EXPECTED_SECTOR && identity->inquiry_valid &&
        printable_field(identity->inquiry_vendor, sizeof(identity->inquiry_vendor) - 1) &&
        printable_field(identity->inquiry_product, sizeof(identity->inquiry_product) - 1) &&
        printable_field(identity->inquiry_revision, sizeof(identity->inquiry_revision) - 1);
}

bool usb_preflight_identity_unchanged(const struct usb_preflight_identity *before,
                                      const struct usb_preflight_identity *after)
{
    if (!before || !after || before->pci_segment!=after->pci_segment || before->pci_vendor!=after->pci_vendor ||
        before->pci_device!=after->pci_device || before->pci_bus!=after->pci_bus || before->pci_slot!=after->pci_slot ||
        before->pci_function!=after->pci_function || before->usb_vid!=after->usb_vid || before->usb_pid!=after->usb_pid ||
        before->usb_revision!=after->usb_revision || before->device_class!=after->device_class ||
        before->device_subclass!=after->device_subclass || before->device_protocol!=after->device_protocol ||
        before->storage_interface_class!=after->storage_interface_class ||
        before->storage_interface_subclass!=after->storage_interface_subclass ||
        before->storage_interface_protocol!=after->storage_interface_protocol ||
        before->root_port!=after->root_port || before->hub_depth!=after->hub_depth ||
        before->route!=after->route || before->lun!=after->lun || before->usb_serial_valid!=after->usb_serial_valid ||
        before->usb_serial_length!=after->usb_serial_length || before->inquiry_valid!=after->inquiry_valid ||
        before->storage_configuration_length!=after->storage_configuration_length ||
        before->storage_configuration_length>sizeof(before->storage_configuration_snapshot) ||
        before->logical_blocks!=after->logical_blocks || before->capacity_bytes!=after->capacity_bytes ||
        before->logical_sector_size!=after->logical_sector_size || before->geometry_valid!=after->geometry_valid ||
        before->removable!=after->removable || before->mass_storage!=after->mass_storage ||
        before->bot_supported!=after->bot_supported || before->vpd80_length!=after->vpd80_length ||
        before->vpd83_length!=after->vpd83_length || before->vpd80_length>sizeof(before->vpd80) ||
        before->vpd83_length>sizeof(before->vpd83)) { return false; }
    if (before->usb_serial_length>sizeof(before->usb_serial) ||
        memcmp(before->usb_serial,after->usb_serial,before->usb_serial_length) ||
        memcmp(before->usb_descriptor_snapshot,after->usb_descriptor_snapshot,sizeof(before->usb_descriptor_snapshot)) ||
        memcmp(before->storage_configuration_snapshot,after->storage_configuration_snapshot,before->storage_configuration_length) ||
        memcmp(before->inquiry_vendor,after->inquiry_vendor,sizeof(before->inquiry_vendor)) ||
        memcmp(before->inquiry_product,after->inquiry_product,sizeof(before->inquiry_product)) ||
        memcmp(before->inquiry_revision,after->inquiry_revision,sizeof(before->inquiry_revision)) ||
        memcmp(before->vpd80,after->vpd80,before->vpd80_length) ||
        memcmp(before->vpd83,after->vpd83,before->vpd83_length)) { return false; }
    return true;
}

static int hex_digit(unsigned int value)
{
    return value < 10 ? (int)('0' + value) : (int)('a' + value - 10);
}

static bool append_hex(char *out, size_t capacity, size_t *at, uint8_t value)
{
    if (*at > capacity || capacity - *at < 2) { return false; }
    out[(*at)++] = (char)hex_digit(value >> 4);
    out[(*at)++] = (char)hex_digit(value & 15u);
    out[*at] = 0;
    return true;
}

enum usb_preflight_vpd83_status usb_preflight_vpd83_identifier_status(
    const uint8_t *page, size_t length, char *identifier, size_t capacity)
{
    if (identifier && capacity) { identifier[0] = 0; }
    if (!length) { return USB_PREFLIGHT_VPD83_ABSENT; }
    if (!identifier || capacity < 4) { return USB_PREFLIGHT_VPD83_OUTPUT_TOO_SMALL; }
    if (!page || length < 4 || page[0] != 0 || page[1] != 0x83 ||
        (size_t)(((size_t)page[2] << 8) | page[3]) + 4 != length) { return USB_PREFLIGHT_VPD83_MALFORMED; }
    size_t best_at = 0, best_length = 0;
    unsigned int best_rank = 0, best_type = 0;
    for (size_t at = 4; at < length;) {
        if (length - at < 4) { return USB_PREFLIGHT_VPD83_MALFORMED; }
        uint8_t code_set=page[at]&15u, code = page[at + 1], n = page[at + 3];
        unsigned int association = (code >> 4) & 3u;
        unsigned int type = code & 15u;
        if ((page[at]&0xf0u) || !n || n > length - at - 4 || (code & 0x40u)) { return USB_PREFLIGHT_VPD83_MALFORMED; }
        unsigned int rank = 0;
        if (!association) {
            if (code_set==1 && type == 3 && (n == 8 || n == 16)) { rank = 3; }
            else if (code_set==1 && type == 2 && (n == 8 || n == 12 || n == 16)) { rank = 2; }
            else if ((code_set==2 || code_set==3) && type == 8 && n == 16) { rank = 1; }
        }
        if (rank > best_rank) { best_rank = rank; best_type = type; best_at = at; best_length = n; }
        else if (rank && rank == best_rank) {
            if (n != best_length || memcmp(page + at + 4, page + best_at + 4, n)) { return USB_PREFLIGHT_VPD83_AMBIGUOUS; }
        }
        at += (size_t)4 + n;
    }
    if (!best_rank) { return USB_PREFLIGHT_VPD83_NO_LU_DESIGNATOR; }
    size_t at = 0;
    identifier[at++] = 't';
    identifier[at++] = (char)('0' + best_type);
    identifier[at++] = ':';
    for (size_t i = 0; i < best_length; ++i) {
        if (!append_hex(identifier, capacity, &at, page[best_at + 4 + i])) {
            identifier[0] = 0; return USB_PREFLIGHT_VPD83_OUTPUT_TOO_SMALL;
        }
    }
    return USB_PREFLIGHT_VPD83_VALID;
}

bool usb_preflight_vpd83_identifier(const uint8_t *page, size_t length,
                                    char *identifier, size_t capacity)
{
    return usb_preflight_vpd83_identifier_status(page,length,identifier,capacity)==USB_PREFLIGHT_VPD83_VALID;
}

const char *usb_preflight_vpd83_status_name(enum usb_preflight_vpd83_status status)
{
    switch (status) {
    case USB_PREFLIGHT_VPD83_ABSENT: return "MISSING";
    case USB_PREFLIGHT_VPD83_MALFORMED: return "MALFORMED";
    case USB_PREFLIGHT_VPD83_NO_LU_DESIGNATOR: return "NO_LU_DESIGNATOR";
    case USB_PREFLIGHT_VPD83_AMBIGUOUS: return "AMBIGUOUS";
    case USB_PREFLIGHT_VPD83_VALID: return "VALID";
    case USB_PREFLIGHT_VPD83_OUTPUT_TOO_SMALL: return "OUTPUT_TOO_SMALL";
    }
    return "MALFORMED";
}

static bool identity_id(const struct usb_preflight_identity *identity, char *out, size_t size)
{
    if (!identity || !identity->vpd83_length || identity->vpd83_length > sizeof(identity->vpd83)) { return false; }
    return usb_preflight_vpd83_identifier(identity->vpd83, identity->vpd83_length, out, size);
}

static bool identity_id_unique(const struct usb_preflight_identity *devices, size_t count, size_t selected)
{
    char selected_id[40], other_id[40];
    if (!identity_id(&devices[selected], selected_id, sizeof(selected_id))) { return false; }
    for (size_t i = 0; i < count; ++i) {
        if (i == selected) { continue; }
        if (!identity_id(&devices[i], other_id, sizeof(other_id))) { continue; }
        size_t a = 0, b = 0;
        while (selected_id[a] && other_id[b] && selected_id[a] == other_id[b]) { ++a; ++b; }
        if (selected_id[a] == other_id[b]) { return false; }
    }
    return true;
}

enum usb_preflight_target_status usb_preflight_target_classify(
    const struct usb_preflight_identity *devices, size_t device_count,
    size_t selected_index, bool operator_confirmed, size_t *candidate_count)
{
    size_t candidates = 0;
    if (candidate_count) { *candidate_count = 0; }
    if (!devices || !device_count) { return USB_PREFLIGHT_DEVICE_UNAVAILABLE; }
    if (device_count > 64) { return USB_PREFLIGHT_IDENTITY_INSUFFICIENT; }
    for (size_t i = 0; i < device_count; ++i) { if (usb_preflight_target_candidate(&devices[i])) { ++candidates; } }
    if (candidate_count) { *candidate_count = candidates; }
    if (candidates > 1) { return USB_PREFLIGHT_MULTIPLE_CANDIDATES; }
    if (selected_index >= device_count) {
        if (candidates == 1) { return USB_PREFLIGHT_TARGET_CANDIDATE; }
        return USB_PREFLIGHT_TARGET_MISMATCH;
    }
    if (!usb_preflight_target_candidate(&devices[selected_index])) { return USB_PREFLIGHT_TARGET_MISMATCH; }
    if (!operator_confirmed || !identity_id_unique(devices, device_count, selected_index)) {
        return USB_PREFLIGHT_IDENTITY_INSUFFICIENT;
    }
    return USB_PREFLIGHT_TARGET_CONFIRMED;
}

const char *usb_preflight_target_status_name(enum usb_preflight_target_status status)
{
    switch (status) {
    case USB_PREFLIGHT_TARGET_CANDIDATE: return "TARGET_CANDIDATE";
    case USB_PREFLIGHT_TARGET_CONFIRMED: return "TARGET_CONFIRMED_FOR_READ_ONLY_INSPECTION";
    case USB_PREFLIGHT_IDENTITY_INSUFFICIENT: return "IDENTITY_INSUFFICIENT";
    case USB_PREFLIGHT_TARGET_MISMATCH: return "TARGET_MISMATCH";
    case USB_PREFLIGHT_MULTIPLE_CANDIDATES: return "MULTIPLE_CANDIDATES";
    case USB_PREFLIGHT_DEVICE_UNAVAILABLE: return "DEVICE_UNAVAILABLE";
    }
    return "IDENTITY_INSUFFICIENT";
}

const char *usb_preflight_result_name(enum usb_preflight_result result)
{
    switch (result) {
    case USB_PREFLIGHT_PASS: return "PASS";
    case USB_PREFLIGHT_FAIL: return "FAIL";
    case USB_PREFLIGHT_INCONCLUSIVE: return "INCONCLUSIVE";
    case USB_PREFLIGHT_NOT_TESTED: return "NOT_TESTED";
    }
    return "INCONCLUSIVE";
}

const char *usb_preflight_partition_status_name(enum usb_preflight_partition_status status)
{
    switch (status) {
    case USB_PREFLIGHT_PARTITION_NONE: return "NONE";
    case USB_PREFLIGHT_PARTITION_MBR_VALID: return "MBR_VALID";
    case USB_PREFLIGHT_PARTITION_GPT_VALID: return "GPT_VALID";
    case USB_PREFLIGHT_PARTITION_INVALID: return "INVALID";
    case USB_PREFLIGHT_PARTITION_UNSUPPORTED: return "UNSUPPORTED";
    case USB_PREFLIGHT_PARTITION_IO_ERROR: return "IO_ERROR";
    case USB_PREFLIGHT_PARTITION_LIMIT: return "LIMIT";
    }
    return "INVALID";
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & (uint32_t)-(int32_t)(crc & 1u));
        }
    }
    return crc;
}

static uint32_t crc32(const uint8_t *data, size_t length)
{
    return ~crc32_update(UINT32_C(0xffffffff), data, length);
}

static bool ranges_overlap(uint64_t a_first, uint64_t a_last, uint64_t b_first, uint64_t b_last)
{
    return a_first <= b_last && b_first <= a_last;
}

static bool read_sector(usb_preflight_read_fn read, void *context, uint64_t lba, uint32_t sector,
                        uint64_t blocks, uint8_t *buffer)
{
    return lba < blocks && read(context, lba, 1, buffer, sector);
}

static bool mbr_parse(const uint8_t *sector, uint32_t sector_size, uint64_t blocks,
                      struct usb_preflight_partition_table *table, bool *protective)
{
    if (sector_size < 512 || sector[510] != 0x55 || sector[511] != 0xaa) { return false; }
    table->scheme = USB_PREFLIGHT_SCHEME_MBR;
    *protective = false;
    unsigned int protective_count = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        const uint8_t *entry = sector + 446 + i * 16;
        uint8_t type = entry[4];
        uint32_t first = le32(entry + 8), count = le32(entry + 12);
        if (!type && !first && !count) { continue; }
        if (!type || !count) { return false; }
        if (type == 0xee) {
            uint32_t expected = blocks - 1 > UINT32_MAX ? UINT32_MAX : (uint32_t)(blocks - 1);
            if (first != 1 || count != expected) { return false; }
            table->protective_mbr = true; *protective = true; ++protective_count; continue;
        }
        uint64_t last;
        if (!first || !add_u64(first, (uint64_t)count - 1, &last) || last >= blocks ||
            table->count >= USB_PREFLIGHT_MAX_PARTITIONS) { return false; }
        struct usb_preflight_partition *part = &table->partitions[table->count++];
        part->index = i + 1; part->first_lba = first; part->last_lba = last; part->mbr_type = type;
        for (uint32_t j = 0; j + 1 < table->count; ++j) {
            if (ranges_overlap(part->first_lba, part->last_lba,
                               table->partitions[j].first_lba, table->partitions[j].last_lba)) { return false; }
        }
    }
    if (*protective && protective_count != 1) { return false; }
    return true;
}

struct gpt_header {
    uint64_t current, backup, first_usable, last_usable, entries_lba;
    uint32_t entries_count, entry_size, entries_crc;
};

static bool gpt_header_parse(const uint8_t *sector_data, uint32_t sector_size, uint64_t blocks,
                             uint64_t expected_lba, struct gpt_header *header)
{
    if (sector_size < 512 || memcmp(sector_data, "EFI PART", 8)) { return false; }
    uint32_t size = le32(sector_data + 12), saved_crc = le32(sector_data + 16);
    if (le32(sector_data + 8)!=UINT32_C(0x00010000) || le32(sector_data + 20) || size < 92 || size > sector_size) { return false; }
    uint8_t copy[4096];
    memcpy(copy, sector_data, size);
    memset(copy + 16, 0, 4);
    if (crc32(copy, size) != saved_crc) { return false; }
    header->current = le64(sector_data + 24);
    header->backup = le64(sector_data + 32);
    header->first_usable = le64(sector_data + 40);
    header->last_usable = le64(sector_data + 48);
    header->entries_lba = le64(sector_data + 72);
    header->entries_count = le32(sector_data + 80);
    header->entry_size = le32(sector_data + 84);
    header->entries_crc = le32(sector_data + 88);
    if (header->current != expected_lba || header->backup >= blocks || header->backup == header->current ||
        header->first_usable < 2 || header->first_usable > header->last_usable ||
        header->last_usable >= blocks || !header->entries_count || header->entries_count > 128 ||
        header->entry_size < 128 || header->entry_size > 1024 || (header->entry_size & 7u) ||
        header->entries_lba >= blocks) { return false; }
    uint64_t bytes = (uint64_t)header->entries_count * header->entry_size;
    uint64_t sectors = (bytes + sector_size - 1) / sector_size;
    uint64_t entries_last = 0;
    if (!sectors || bytes > USB_PREFLIGHT_GPT_BYTES || sectors > blocks - header->entries_lba ||
        !add_u64(header->entries_lba, sectors - 1, &entries_last) ||
        ranges_overlap(header->entries_lba, entries_last, header->current, header->current) ||
        ranges_overlap(header->entries_lba, entries_last, header->backup, header->backup) ||
        ranges_overlap(header->entries_lba, header->entries_lba + sectors - 1,
                       header->first_usable, header->last_usable)) { return false; }
    return true;
}

static bool guid_zero(const uint8_t *guid)
{
    for (unsigned int i = 0; i < 16; ++i) { if (guid[i]) { return false; } }
    return true;
}

static bool gpt_entries_read(usb_preflight_read_fn read, void *context, uint32_t sector_size,
                             const struct gpt_header *header, uint8_t *entries)
{
    uint64_t bytes = (uint64_t)header->entries_count * header->entry_size;
    uint32_t count = (uint32_t)((bytes + sector_size - 1) / sector_size);
    if (!read(context, header->entries_lba, count, entries, (size_t)count * sector_size)) { return false; }
    return crc32(entries, (size_t)bytes) == header->entries_crc;
}

static bool gpt_partitions_parse(const uint8_t *entries, const struct gpt_header *header,
                                 struct usb_preflight_partition_table *table)
{
    if (header->entries_count > USB_PREFLIGHT_MAX_PARTITIONS) { return false; }
    for (uint32_t i = 0; i < header->entries_count; ++i) {
        const uint8_t *entry = entries + (size_t)i * header->entry_size;
        if (guid_zero(entry)) { continue; }
        uint64_t first = le64(entry + 32), last = le64(entry + 40);
        if (first > last || first < header->first_usable || last > header->last_usable || guid_zero(entry + 16)) { return false; }
        struct usb_preflight_partition *part = &table->partitions[table->count++];
        part->index = i + 1; part->first_lba = first; part->last_lba = last;
        memcpy(part->type_guid, entry, 16); memcpy(part->unique_guid, entry + 16, 16);
        for (uint32_t j = 0; j + 1 < table->count; ++j) {
            if (ranges_overlap(part->first_lba, part->last_lba,
                               table->partitions[j].first_lba, table->partitions[j].last_lba) ||
                (!guid_zero(part->unique_guid) && !memcmp(part->unique_guid, table->partitions[j].unique_guid, 16))) { return false; }
        }
    }
    return true;
}

static enum usb_preflight_partition_status gpt_inspect(usb_preflight_read_fn read, void *context,
    uint64_t blocks, uint32_t sector_size, struct usb_preflight_partition_table *table)
{
    static uint8_t primary_sector[4096], backup_sector[4096];
    static uint8_t primary_entries[USB_PREFLIGHT_GPT_BYTES], backup_entries[USB_PREFLIGHT_GPT_BYTES];
    struct gpt_header primary, backup;
    if (!read_sector(read, context, 1, sector_size, blocks, primary_sector)) { return USB_PREFLIGHT_PARTITION_IO_ERROR; }
    if (!gpt_header_parse(primary_sector, sector_size, blocks, 1, &primary)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    if (!gpt_entries_read(read, context, sector_size, &primary, primary_entries)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    table->primary_crc_valid = true;
    if (primary.backup != blocks - 1 || !read_sector(read, context, primary.backup, sector_size, blocks, backup_sector)) {
        return USB_PREFLIGHT_PARTITION_INVALID;
    }
    if (!gpt_header_parse(backup_sector, sector_size, blocks, blocks - 1, &backup) || backup.backup != 1 ||
        backup.first_usable != primary.first_usable || backup.last_usable != primary.last_usable ||
        backup.entries_count != primary.entries_count || backup.entry_size != primary.entry_size ||
        backup.entries_crc != primary.entries_crc || memcmp(primary_sector+56,backup_sector+56,16) ||
        ranges_overlap(primary.entries_lba,
            primary.entries_lba + ((uint64_t)primary.entries_count * primary.entry_size + sector_size - 1) / sector_size - 1,
            backup.entries_lba,
            backup.entries_lba + ((uint64_t)backup.entries_count * backup.entry_size + sector_size - 1) / sector_size - 1)) {
        return USB_PREFLIGHT_PARTITION_INVALID;
    }
    if (!gpt_entries_read(read, context, sector_size, &backup, backup_entries)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    table->backup_crc_valid = true;
    uint64_t entry_bytes = (uint64_t)primary.entries_count * primary.entry_size;
    if (memcmp(primary_entries, backup_entries, (size_t)entry_bytes)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    if (primary.entries_count > USB_PREFLIGHT_MAX_PARTITIONS) { return USB_PREFLIGHT_PARTITION_LIMIT; }
    table->scheme = USB_PREFLIGHT_SCHEME_GPT;
    if (!gpt_partitions_parse(primary_entries, &primary, table)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    return USB_PREFLIGHT_PARTITION_GPT_VALID;
}

enum usb_preflight_partition_status usb_preflight_partition_inspect(
    usb_preflight_read_fn read, void *context, uint64_t logical_blocks,
    uint32_t sector_size, struct usb_preflight_partition_table *table)
{
    if (!table || !read || !logical_blocks || (sector_size != 512 && sector_size != 4096) ||
        logical_blocks < 2) { return USB_PREFLIGHT_PARTITION_UNSUPPORTED; }
    memset(table, 0, sizeof(*table));
    uint8_t sector[4096];
    if (!read_sector(read, context, 0, sector_size, logical_blocks, sector)) { return USB_PREFLIGHT_PARTITION_IO_ERROR; }
    if (sector[510] != 0x55 || sector[511] != 0xaa) {
        bool empty = true;
        for (uint32_t i = 0; i < sector_size; ++i) { if (sector[i]) { empty = false; break; } }
        return empty ? USB_PREFLIGHT_PARTITION_NONE : USB_PREFLIGHT_PARTITION_INVALID;
    }
    bool protective = false;
    if (!mbr_parse(sector, sector_size, logical_blocks, table, &protective)) { return USB_PREFLIGHT_PARTITION_INVALID; }
    if (protective) {
        if (table->count) { table->scheme=USB_PREFLIGHT_SCHEME_MBR; return USB_PREFLIGHT_PARTITION_UNSUPPORTED; }
        table->protective_mbr = true;
        table->count = 0;
        return gpt_inspect(read, context, logical_blocks, sector_size, table);
    }
    if (!table->count) { table->scheme = USB_PREFLIGHT_SCHEME_NONE; return USB_PREFLIGHT_PARTITION_NONE; }
    return USB_PREFLIGHT_PARTITION_MBR_VALID;
}
