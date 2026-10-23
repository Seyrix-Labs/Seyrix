#include <seyrix/arch.h>
#include <seyrix/boot.h>
#include <seyrix/framebuffer.h>
#include <seyrix/log.h>
#include <seyrix/pci.h>
#include <stdint.h>

#if !defined(SEYRIX_FRAMEBUFFER_OWNERSHIP_DIAGNOSTIC)
#error "framebuffer_ownership.c is exclusive to the read-only ownership profile"
#endif

#define FW_CFG_SELECTOR_PORT UINT16_C(0x510)
#define FW_CFG_DATA_PORT UINT16_C(0x511)
#define FW_CFG_FILE_DIR UINT16_C(0x0019)
#define FW_CFG_MAX_FILES 512u
#define RUN_ID_LENGTH 32u
#define RUN_ID_PATH "opt/org.seyrix/framebuffer-ownership/run-id"

struct text_line { char data[512]; unsigned int used; bool valid; };
static char run_id[RUN_ID_LENGTH + 1];
static uint64_t guest_device_count;

static void fw_cfg_select(uint16_t selector)
{
    __asm__ volatile ("outw %0,%w1" : : "a"(selector), "d"(FW_CFG_SELECTOR_PORT) : "memory");
}

static uint8_t fw_cfg_read_byte(void)
{
    uint8_t value;
    __asm__ volatile ("inb %w1,%0" : "=a"(value) : "d"(FW_CFG_DATA_PORT) : "memory");
    return value;
}

static void fw_cfg_read(uint8_t *out, unsigned int length)
{
    for (unsigned int i = 0; i < length; ++i) { out[i] = fw_cfg_read_byte(); }
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
           (uint32_t)bytes[2] << 8 | bytes[3];
}

static uint16_t be16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static bool name_matches(const uint8_t *name)
{
    static const char expected[] = RUN_ID_PATH;
    unsigned int i = 0;
    while (expected[i] && name[i] == (uint8_t)expected[i]) { ++i; }
    return !expected[i] && name[i] == 0;
}

static bool read_run_id(void)
{
    uint8_t signature[4];
    fw_cfg_select(0);
    fw_cfg_read(signature, sizeof(signature));
    if (signature[0] != 'Q' || signature[1] != 'E' || signature[2] != 'M' || signature[3] != 'U') {
        return false;
    }

    fw_cfg_select(FW_CFG_FILE_DIR);
    uint8_t count_bytes[4];
    fw_cfg_read(count_bytes, sizeof(count_bytes));
    uint32_t count = be32(count_bytes);
    if (count == 0 || count > FW_CFG_MAX_FILES) { return false; }

    uint16_t selector = 0;
    uint32_t size = 0;
    bool found = false;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t entry[64];
        fw_cfg_read(entry, sizeof(entry));
        if (!name_matches(entry + 8)) { continue; }
        size = be32(entry);
        selector = be16(entry + 4);
        found = true;
        break;
    }
    if (!found || (size != RUN_ID_LENGTH && size != RUN_ID_LENGTH + 1u) || selector < 0x20) { return false; }

    fw_cfg_select(selector);
    uint8_t token[RUN_ID_LENGTH + 1];
    fw_cfg_read(token, size);
    if (size == RUN_ID_LENGTH + 1u && token[RUN_ID_LENGTH] != 0) { return false; }
    for (unsigned int i = 0; i < RUN_ID_LENGTH; ++i) {
        uint8_t c = token[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) { return false; }
        run_id[i] = (char)c;
    }
    run_id[RUN_ID_LENGTH] = '\0';
    return true;
}

static void line_add_char(struct text_line *line, char c)
{
    if (line->used + 1 >= sizeof(line->data)) { line->valid = false; return; }
    line->data[line->used++] = c;
}

static void line_add_text(struct text_line *line, const char *text)
{
    while (*text) { line_add_char(line, *text++); }
}

static void line_add_decimal(struct text_line *line, const char *name, uint64_t value)
{
    char digits[20];
    unsigned int count = 0;
    line_add_text(line, name);
    line_add_char(line, '=');
    do { digits[count++] = (char)('0' + value % 10); value /= 10; } while (value && count < sizeof(digits));
    while (count) { line_add_char(line, digits[--count]); }
}

static void line_add_hex(struct text_line *line, const char *name, uint64_t value, unsigned int digits)
{
    static const char alphabet[] = "0123456789abcdef";
    line_add_text(line, name);
    line_add_text(line, "=0x");
    if (digits > 16) { line->valid = false; return; }
    for (unsigned int i = 0; i < digits; ++i) {
        unsigned int shift = (digits - i - 1) * 4;
        line_add_char(line, alphabet[(value >> shift) & 15]);
    }
}

static void line_add_bdf(struct text_line *line, struct pci_device device)
{
    static const char alphabet[] = "0123456789abcdef";
    line_add_text(line, "bdf=");
    const uint64_t values[] = { device.segment, device.bus, device.device, device.function };
    const unsigned int widths[] = { 4, 2, 2, 1 };
    for (unsigned int part = 0; part < 4; ++part) {
        if (part == 1 || part == 2) { line_add_char(line, ':'); }
        else if (part == 3) { line_add_char(line, '.'); }
        for (unsigned int i = 0; i < widths[part]; ++i) {
            unsigned int shift = (widths[part] - i - 1) * 4;
            line_add_char(line, alphabet[(values[part] >> shift) & 15]);
        }
    }
}

static void line_emit(struct text_line *line)
{
    if (!line->valid) {
        log_text("SEYRIX_OWNERSHIP_FAIL reason=record-overflow\n");
        return;
    }
    line_add_char(line, '\n');
    line->data[line->used] = '\0';
    log_text(line->data);
}

static bool observe_device(struct pci_device device, uint32_t class_code, void *context)
{
    (void)context;
    ++guest_device_count;
    struct text_line line = { .valid = true };
    line_add_text(&line, "SEYRIX_OWNERSHIP_PCI run_id="); line_add_text(&line, run_id);
    line_add_char(&line, ' '); line_add_bdf(&line, device);
    line_add_hex(&line, " vendor", device.vendor_id, 4);
    line_add_hex(&line, " device", device.device_id, 4);
    line_add_hex(&line, " class", device.class_code, 2);
    line_add_hex(&line, " subclass", device.subclass, 2);
    line_add_hex(&line, " prog_if", device.prog_if, 2);
    line_add_hex(&line, " header_type", device.header_type, 2);
    line_add_decimal(&line, " class_code", class_code);
    line_add_decimal(&line, " bar_count", (device.header_type & 127) == 0 ? 6 : ((device.header_type & 127) == 1 ? 2 : 0));
    line_emit(&line);

    for (unsigned int i = 0; i < 6; ++i) {
        struct pci_bar bar = device.bars[i];
        struct text_line region = { .valid = true };
        line_add_text(&region, "SEYRIX_OWNERSHIP_BAR run_id="); line_add_text(&region, run_id);
        line_add_char(&region, ' '); line_add_bdf(&region, device);
        line_add_decimal(&region, " index", i);
        line_add_hex(&region, " base", bar.base, 16);
        line_add_decimal(&region, " assigned", bar.assigned ? 1 : 0);
        line_add_decimal(&region, " io", bar.io ? 1 : 0);
        line_add_decimal(&region, " wide", bar.wide ? 1 : 0);
        line_add_decimal(&region, " prefetchable", bar.prefetchable ? 1 : 0);
        line_add_decimal(&region, " upper_half", bar.upper_half ? 1 : 0);
        line_add_decimal(&region, " size_known", bar.size_known ? 1 : 0);
        line_add_hex(&region, " size", bar.size, 16);
        line_emit(&region);
    }
    return true;
}

void framebuffer_ownership_diagnostic_run(void)
{
    if (!read_run_id()) {
        log_text("SEYRIX_OWNERSHIP_FAIL reason=missing-or-invalid-fw_cfg-run-id\n");
        arch_halt();
    }
    struct text_line begin = { .valid = true };
    line_add_text(&begin, "SEYRIX_OWNERSHIP_BEGIN run_id="); line_add_text(&begin, run_id);
    line_add_text(&begin, boot_info.uefi ? " firmware=UEFI\n" : " firmware=BIOS\n");
    line_emit(&begin);

    struct framebuffer_ownership_observation fb;
    if (!framebuffer_ownership_observe(&fb)) {
        log_text("SEYRIX_OWNERSHIP_FAIL reason=no-validated-limine-framebuffer\n");
        arch_halt();
    }
    struct text_line line = { .valid = true };
    line_add_text(&line, "SEYRIX_OWNERSHIP_FB run_id="); line_add_text(&line, run_id);
    line_add_hex(&line, " physical", fb.physical, 16);
    line_add_hex(&line, " bytes", fb.bytes, 16);
    line_add_hex(&line, " width", fb.width, 8);
    line_add_hex(&line, " height", fb.height, 8);
    line_add_hex(&line, " pitch", fb.pitch, 8);
    line_add_hex(&line, " bpp", fb.bpp, 4);
    line_add_hex(&line, " selected_index", fb.selected_index, 4);
    line_add_hex(&line, " framebuffer_count", fb.framebuffer_count, 4);
    line_emit(&line);

    pci_enumerate(observe_device, 0);
    struct text_line end = { .valid = true };
    line_add_text(&end, "SEYRIX_OWNERSHIP_END run_id="); line_add_text(&end, run_id);
    line_add_decimal(&end, " guest_device_count", guest_device_count);
    line_add_decimal(&end, " pci_config_write_attempts", pci_diagnostic_config_write_attempts());
    line_add_decimal(&end, " active_bar_probe_attempts", pci_diagnostic_bar_probe_attempts());
    line_add_text(&end, " result=OK");
    line_emit(&end);
    arch_halt();
}
