#include <seyrix/mbr.h>
#include <seyrix/sync.h>
#include <seyrix/log.h>

static uint8_t sector[4096];
static bool scanning;

static const char *const entry_names[MBR_PARTITIONS] = {
    "entry 1", "entry 2", "entry 3", "entry 4"
};

static void entry_log(const char *device, unsigned int index, const char *reason)
{
    log_text("MBR "); log_text(device); log_text(" "); log_text(entry_names[index]);
    log_text(": "); log_text(reason); log_text("\n");
}

static void entry_fields_log(const char *device, unsigned int index, uint8_t boot,
                             uint8_t type, uint64_t first, uint64_t count)
{
    log_text("MBR "); log_text(device); log_text(" "); log_text(entry_names[index]);
    log_text(" boot/type (boot high): "); log_hex("", ((uint64_t)boot << 8) | type);
    log_text("MBR "); log_text(device); log_text(" "); log_text(entry_names[index]);
    log_text(" first LBA (512-byte units): "); log_hex("", first);
    log_text("MBR "); log_text(device); log_text(" "); log_text(entry_names[index]);
    log_text(" sector count (512-byte units): "); log_hex("", count);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool extended(uint8_t type)
{
    return type == 0x05 || type == 0x0f || type == 0x85;
}

static enum mbr_result parse(const uint8_t *p, size_t bytes, uint32_t logical_size,
                             uint64_t blocks, struct mbr_table *out,
                             const char *device, bool diagnostic)
{
    if (!out) { return MBR_INVALID; }
    *out = (struct mbr_table){0};
    if (!p || (logical_size != 512 && logical_size != 4096) || bytes != logical_size || !blocks) { return MBR_INVALID; }
    if (p[510] != 0x55 || p[511] != 0xaa) {
        if (diagnostic) {
            for (unsigned int i = 0; i < MBR_PARTITIONS; ++i) {
                const uint8_t *entry = p + 446u + 16u * i;
                entry_fields_log(device, i, entry[0], entry[4], le32(entry + 8), le32(entry + 12));
                entry_log(device, i, "not considered: missing 0xaa55 signature");
            }
        }
        return MBR_NONE;
    }

    uint64_t factor = logical_size / 512u;
    if (blocks > UINT64_MAX / factor) {
        if (diagnostic) { log_text("MBR "); log_text(device); log_text(": rejected: capacity conversion overflow\n"); }
        return MBR_INVALID;
    }
    uint64_t capacity_512 = blocks * factor;
    bool found = false;
    for (unsigned int i = 0; i < MBR_PARTITIONS; ++i) {
        const uint8_t *entry = p + 446u + 16u * i;
        uint8_t boot = entry[0], type = entry[4];
        uint64_t first_512 = le32(entry + 8), count_512 = le32(entry + 12);
        if (diagnostic) { entry_fields_log(device, i, boot, type, first_512, count_512); }
        if (!type) {
            if ((boot != 0) || first_512 || count_512) {
                if (diagnostic) { entry_log(device, i, "rejected: empty type has nonzero fields"); }
                *out = (struct mbr_table){0}; return MBR_INVALID;
            }
            if (diagnostic) { entry_log(device, i, "empty"); }
            continue;
        }
        found = true;
        if (type == 0xee) {
            if (diagnostic) { entry_log(device, i, "rejected: protective GPT entry; GPT path did not publish"); }
            *out = (struct mbr_table){0}; return MBR_UNSUPPORTED;
        } /* Protective or hybrid GPT. */
        if (extended(type)) {
            if (diagnostic) { entry_log(device, i, "rejected: extended/logical chains unsupported"); }
            *out = (struct mbr_table){0}; return MBR_UNSUPPORTED;
        } /* Extended chains are deliberately out of scope. */
        if (boot != 0 && boot != 0x80) {
            if (diagnostic) { entry_log(device, i, "rejected: invalid boot indicator"); }
            *out = (struct mbr_table){0}; return MBR_INVALID;
        }
        if (!first_512 || !count_512) {
            if (diagnostic) { entry_log(device, i, "rejected: zero start or sector count"); }
            *out = (struct mbr_table){0}; return MBR_INVALID;
        }
        if (first_512 >= capacity_512 || count_512 > capacity_512 - first_512) {
            if (diagnostic) { entry_log(device, i, "rejected: range exceeds device capacity"); }
            *out = (struct mbr_table){0}; return MBR_INVALID;
        }
        if (first_512 % factor || count_512 % factor) {
            if (diagnostic) { entry_log(device, i, "rejected: range is not aligned to logical block size"); }
            *out = (struct mbr_table){0}; return MBR_INVALID;
        }

        struct mbr_partition item = {
            .first = first_512 / factor,
            .blocks = count_512 / factor,
            .index = (uint8_t)(i + 1),
            .type = type
        };
        for (unsigned int j = 0; j < out->count; ++j) {
            const struct mbr_partition *old = &out->partitions[j];
            if (item.first < old->first + old->blocks && old->first < item.first + item.blocks) {
                if (diagnostic) { entry_log(device, i, "rejected: overlaps an earlier primary entry"); }
                *out = (struct mbr_table){0}; return MBR_INVALID;
            }
        }
        out->partitions[out->count++] = item;
        if (diagnostic) { entry_log(device, i, "accepted as primary partition"); }
    }
    if (!found) {
        if (diagnostic) { log_text("MBR "); log_text(device); log_text(": no primary partitions in signed table\n"); }
        return MBR_NONE;
    }
    return MBR_OK;
}

enum mbr_result mbr_parse(const uint8_t *p, size_t bytes, uint32_t logical_size,
                          uint64_t blocks, struct mbr_table *out)
{
    return parse(p, bytes, logical_size, blocks, out, "", false);
}

enum mbr_result mbr_scan(struct block_device *d, struct mbr_table *out)
{
    if (!d || !out || d->parent || (d->sector_size != 512 && d->sector_size != 4096) || !d->blocks) {
        log_text("MBR scan rejected: invalid root block device or output table\n");
        return MBR_INVALID;
    }
    irq_state flags = arch_irq_save();
    if (scanning) { arch_irq_restore(flags); log_text("MBR scan rejected: scanner busy\n"); return MBR_LIMIT; }
    scanning = true;
    arch_irq_restore(flags);

    enum mbr_result result;
    if (block_read(d, 0, 1, sector, d->sector_size) != BLOCK_OK) {
        log_text("MBR "); log_text(d->name); log_text(": LBA 0 read failed\n");
        result = MBR_IO;
    } else {
        log_text("MBR "); log_text(d->name); log_text(" signature [511:510] (expected aa55): ");
        log_hex("", ((uint16_t)sector[511] << 8) | sector[510]);
        result = parse(sector, d->sector_size, d->sector_size, d->blocks, out, d->name, true);
    }
    if (result != MBR_OK && out) { *out = (struct mbr_table){0}; }
    static const char *const results[] = {"none", "valid", "invalid", "unsupported", "I/O error", "scan limit"};
    log_text("MBR "); log_text(d->name); log_text(" scan result: "); log_text(results[result]); log_text("\n");
    if (result == MBR_OK) { log_hex("MBR accepted primary partition count: ", out->count); }

    flags = arch_irq_save(); scanning = false; arch_irq_restore(flags);
    return result;
}

enum mbr_result mbr_publish(struct block_device *d, const struct mbr_table *table)
{
    if (!d || !table || d->parent || !table->count || table->count > MBR_PARTITIONS) {
        log_text("MBR publication rejected: invalid root or partition table\n");
        return MBR_INVALID;
    }
    struct block_device *created[MBR_PARTITIONS] = {0};
    const char *failure_reason = "partition validation failed";
    unsigned int failure_index = 0;
    irq_state flags = arch_irq_save();
    for (unsigned int i = 0; i < table->count; ++i) {
        const struct mbr_partition *part = &table->partitions[i];
        if (!part->index || part->index > MBR_PARTITIONS || !part->blocks || part->first >= d->blocks ||
            part->blocks > d->blocks - part->first) {
            failure_index = i; failure_reason = "invalid partition index or out-of-range extent"; goto failure;
        }
        for (unsigned int j = 0; j < i; ++j) {
            const struct mbr_partition *old = &table->partitions[j];
            if (part->index == old->index) {
                failure_index = i; failure_reason = "duplicate partition index"; goto failure;
            }
            if (part->first < old->first + old->blocks && old->first < part->first + part->blocks) {
                failure_index = i; failure_reason = "overlapping partition extents"; goto failure;
            }
        }
        char name[BLOCK_NAME]; unsigned int n = 0;
        while (d->name[n] && n < BLOCK_NAME - 12) { name[n] = d->name[n]; ++n; }
        if (d->name[n]) { failure_index = i; failure_reason = "root name leaves no room for child name"; goto failure; }
        name[n++] = 'p'; char digits[4]; unsigned int count = 0, index = part->index;
        do { digits[count++] = (char)('0' + index % 10); index /= 10; } while (index);
        while (count) { name[n++] = digits[--count]; }
        name[n] = 0;
        created[i] = block_partition(d, name, part->first, part->blocks);
        if (!created[i]) {
            failure_index = i; failure_reason = "block registry rejected child (name collision, range, or capacity)"; goto failure;
        }
    }
    arch_irq_restore(flags);
    for (unsigned int i = 0; i < table->count; ++i) {
        log_text("MBR published child: "); log_text(created[i]->name); log_text("\n");
        log_hex("  first block: ", created[i]->first);
        log_hex("  block count: ", created[i]->blocks);
    }
    return MBR_OK;

failure:
    for (unsigned int i = 0; i < table->count; ++i) { if (created[i]) { (void)block_unregister(created[i]); } }
    arch_irq_restore(flags);
    log_text("MBR publication "); log_text(d->name); log_text(" failed at table entry ");
    log_hex("", failure_index + 1); log_text("  reason: "); log_text(failure_reason); log_text("\n");
    log_text("MBR publication rollback: created children removed\n");
    return MBR_LIMIT;
}
