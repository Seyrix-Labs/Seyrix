#include <seyrix/virtio_gpu_auth.h>
#include <seyrix/memory.h>
#include "monocypher-ed25519.h"

#ifdef SEYRIX_VGPU_AUTH_HOST_TEST
const uint8_t vgpu_auth_test_public_key_bytes[32] = {
    0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7,
    0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
    0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25,
    0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a
};
#define trusted_public_key vgpu_auth_test_public_key_bytes
#elif defined(SEYRIX_VGPU_AUTH_HOST_LIBRARY)
const uint8_t vgpu_auth_host_trusted_public_key_bytes[32] = {
    0x8a, 0xc2, 0xd3, 0xa7, 0xb4, 0xa1, 0x2d, 0x6d,
    0x9f, 0x8f, 0x6c, 0x58, 0xcd, 0x51, 0xaa, 0xc2,
    0x0c, 0x6a, 0x41, 0x9a, 0xcf, 0x27, 0x22, 0x5a,
    0x7a, 0x7c, 0xa5, 0xa5, 0x17, 0x2c, 0x29, 0x42
};
#define trusted_public_key vgpu_auth_host_trusted_public_key_bytes
#else
/* Public half of the signing key. The corresponding seed is host-only. */
static const uint8_t trusted_public_key[32] = {
    0x8a, 0xc2, 0xd3, 0xa7, 0xb4, 0xa1, 0x2d, 0x6d,
    0x9f, 0x8f, 0x6c, 0x58, 0xcd, 0x51, 0xaa, 0xc2,
    0x0c, 0x6a, 0x41, 0x9a, 0xcf, 0x27, 0x22, 0x5a,
    0x7a, 0x7c, 0xa5, 0xa5, 0x17, 0x2c, 0x29, 0x42
};
#endif

enum {
    OFF_MAGIC = 0,
    OFF_VERSION = 4,
    OFF_LENGTH = 6,
    OFF_RUN_ID = 8,
    OFF_CHALLENGE = 24,
    OFF_PROFILE = 56,
    OFF_QEMU = 88,
    OFF_BIOS = 120,
    OFF_VGA_ROM = 152,
    OFF_ISO = 184,
    OFF_EVIDENCE = 216,
    OFF_GPU = 248,
    OFF_VGA = 294,
    OFF_FRAMEBUFFER = 324,
    OFF_RESERVED = 357,
    OFF_RESULT = 358,
    OFF_OPERATION = 359,
    OFF_TWO_OUTPUT = VGPU_AUTH_MANIFEST_BYTES,
    OFF_TWO_OUTPUT_MAX_AGE_MS = OFF_TWO_OUTPUT,
    OFF_TWO_OUTPUT_MAX_OUTPUTS = OFF_TWO_OUTPUT_MAX_AGE_MS + 4,
    OFF_TWO_OUTPUT_OUTPUT_COUNT = OFF_TWO_OUTPUT_MAX_OUTPUTS + 1,
    OFF_TWO_OUTPUT_SCANOUT_IDS = OFF_TWO_OUTPUT_OUTPUT_COUNT + 1,
    OFF_TWO_OUTPUT_MODES = OFF_TWO_OUTPUT_SCANOUT_IDS + VGPU_AUTH_TWO_OUTPUT_COUNT,
    OFF_TWO_OUTPUT_EDID_MASK = OFF_TWO_OUTPUT_MODES + VGPU_AUTH_TWO_OUTPUT_COUNT * 16,
    OFF_TWO_OUTPUT_RESOURCE_FORMAT = OFF_TWO_OUTPUT_EDID_MASK + 1,
    OFF_TWO_OUTPUT_PER_RESOURCES = OFF_TWO_OUTPUT_RESOURCE_FORMAT + 4,
    OFF_TWO_OUTPUT_PER_BYTES = OFF_TWO_OUTPUT_PER_RESOURCES + VGPU_AUTH_TWO_OUTPUT_COUNT * 2,
    OFF_TWO_OUTPUT_PER_PAGES = OFF_TWO_OUTPUT_PER_BYTES + VGPU_AUTH_TWO_OUTPUT_COUNT * 8,
    OFF_TWO_OUTPUT_AGG_RESOURCES = OFF_TWO_OUTPUT_PER_PAGES + VGPU_AUTH_TWO_OUTPUT_COUNT * 2,
    OFF_TWO_OUTPUT_AGG_BYTES = OFF_TWO_OUTPUT_AGG_RESOURCES + 2,
    OFF_TWO_OUTPUT_AGG_PAGES = OFF_TWO_OUTPUT_AGG_BYTES + 8,
    OFF_TWO_OUTPUT_COMMAND_MASK = OFF_TWO_OUTPUT_AGG_PAGES + 2
};

_Static_assert(OFF_OPERATION + 1 == VGPU_AUTH_MANIFEST_BYTES,
               "authorization manifest byte layout changed");
_Static_assert(OFF_TWO_OUTPUT_COMMAND_MASK + 4 == VGPU_AUTH_TWO_OUTPUT_MANIFEST_BYTES,
               "two-output authorization manifest byte layout changed");
_Static_assert(VGPU_AUTH_FRAME_BYTES <= VGPU_AUTH_MAX_FRAME_BYTES,
               "authorization transport exceeds its fixed bound");
_Static_assert(VGPU_AUTH_TWO_OUTPUT_FRAME_BYTES <= VGPU_AUTH_MAX_FRAME_BYTES,
               "two-output authorization transport exceeds its fixed bound");

static uint16_t read_be16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static uint32_t read_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static uint64_t read_be64(const uint8_t *p)
{
    return (uint64_t)read_be32(p) << 32 | read_be32(p + 4);
}

static bool all_zero(const uint8_t *bytes, size_t length)
{
    uint8_t value = 0;
    for (size_t i = 0; i < length; ++i) { value |= bytes[i]; }
    return value == 0;
}

bool vgpu_auth_verify_detached(const uint8_t *message, size_t message_bytes,
                               const uint8_t signature[VGPU_AUTH_SIGNATURE_BYTES])
{
    return message && message_bytes && signature &&
        crypto_ed25519_check(signature, trusted_public_key, message, message_bytes) == 0;
}

static void read_device(const uint8_t *p, struct vgpu_auth_device_claim *out)
{
    out->segment = read_be16(p);
    out->bus = p[2]; out->device = p[3]; out->function = p[4];
    out->vendor_id = read_be16(p + 5); out->device_id = read_be16(p + 7);
    out->class_code = p[9]; out->subclass = p[10]; out->prog_if = p[11];
    out->command = read_be16(p + 12);
    out->bar1_base = read_be64(p + 14); out->bar1_size = read_be64(p + 22);
    out->bar4_base = read_be64(p + 30); out->bar4_size = read_be64(p + 38);
}

static void read_vga(const uint8_t *p, struct vgpu_auth_vga_claim *out)
{
    out->segment = read_be16(p);
    out->bus = p[2]; out->device = p[3]; out->function = p[4];
    out->vendor_id = read_be16(p + 5); out->device_id = read_be16(p + 7);
    out->class_code = p[9]; out->subclass = p[10]; out->prog_if = p[11];
    out->command = read_be16(p + 12);
    out->bar0_base = read_be64(p + 14); out->bar0_size = read_be64(p + 22);
}

static void read_framebuffer(const uint8_t *p,
                             struct vgpu_auth_framebuffer_claim *out)
{
    out->physical = read_be64(p); out->bytes = read_be64(p + 8);
    out->width = read_be32(p + 16); out->height = read_be32(p + 20);
    out->pitch = read_be32(p + 24); out->bpp = read_be16(p + 28);
    out->selected_index = p[30]; out->framebuffer_count = p[31];
    out->mapping_stable = p[32];
}

static void read_two_output(const uint8_t *p,
                            struct vgpu_auth_two_output_claim *out)
{
    out->max_age_ms = read_be32(p);
    out->max_outputs = p[4];
    out->output_count = p[5];
    out->scanout_ids[0] = p[6];
    out->scanout_ids[1] = p[7];
    for (size_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        const uint8_t *mode = p + 8 + i * 16;
        out->modes[i] = (struct vgpu_auth_rect_claim){
            .x = read_be32(mode), .y = read_be32(mode + 4),
            .width = read_be32(mode + 8), .height = read_be32(mode + 12)
        };
    }
    out->edid_valid_mask = p[40];
    out->resource_format = read_be32(p + 41);
    out->per_output_max_resources[0] = read_be16(p + 45);
    out->per_output_max_resources[1] = read_be16(p + 47);
    out->per_output_max_bytes[0] = read_be64(p + 49);
    out->per_output_max_bytes[1] = read_be64(p + 57);
    out->per_output_max_pages[0] = read_be16(p + 65);
    out->per_output_max_pages[1] = read_be16(p + 67);
    out->aggregate_max_resources = read_be16(p + 69);
    out->aggregate_max_bytes = read_be64(p + 71);
    out->aggregate_max_pages = read_be16(p + 79);
    out->command_mask = read_be32(p + 81);
}

static bool device_equal(const struct vgpu_auth_device_claim *a,
                         const struct vgpu_auth_device_claim *b)
{
    return a->segment == b->segment && a->bus == b->bus &&
           a->device == b->device && a->function == b->function &&
           a->vendor_id == b->vendor_id && a->device_id == b->device_id &&
           a->class_code == b->class_code && a->subclass == b->subclass &&
           a->prog_if == b->prog_if && a->command == b->command &&
           a->bar1_base == b->bar1_base && a->bar1_size == b->bar1_size &&
           a->bar4_base == b->bar4_base && a->bar4_size == b->bar4_size;
}

static bool vga_equal(const struct vgpu_auth_vga_claim *a,
                      const struct vgpu_auth_vga_claim *b)
{
    return a->segment == b->segment && a->bus == b->bus &&
           a->device == b->device && a->function == b->function &&
           a->vendor_id == b->vendor_id && a->device_id == b->device_id &&
           a->class_code == b->class_code && a->subclass == b->subclass &&
           a->prog_if == b->prog_if && a->command == b->command &&
           a->bar0_base == b->bar0_base && a->bar0_size == b->bar0_size;
}

static bool framebuffer_equal(const struct vgpu_auth_framebuffer_claim *a,
                              const struct vgpu_auth_framebuffer_claim *b)
{
    return a->physical == b->physical && a->bytes == b->bytes &&
           a->width == b->width && a->height == b->height &&
           a->pitch == b->pitch && a->bpp == b->bpp &&
           a->selected_index == b->selected_index &&
           a->framebuffer_count == b->framebuffer_count &&
           a->mapping_stable == b->mapping_stable;
}

static bool two_output_equal(const struct vgpu_auth_two_output_claim *a,
                             const struct vgpu_auth_two_output_claim *b)
{
    if (a->max_age_ms != b->max_age_ms || a->max_outputs != b->max_outputs ||
        a->output_count != b->output_count ||
        a->edid_valid_mask != b->edid_valid_mask ||
        a->resource_format != b->resource_format ||
        a->aggregate_max_resources != b->aggregate_max_resources ||
        a->aggregate_max_bytes != b->aggregate_max_bytes ||
        a->aggregate_max_pages != b->aggregate_max_pages ||
        a->command_mask != b->command_mask) { return false; }
    for (size_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
        if (a->scanout_ids[i] != b->scanout_ids[i] ||
            a->modes[i].x != b->modes[i].x || a->modes[i].y != b->modes[i].y ||
            a->modes[i].width != b->modes[i].width ||
            a->modes[i].height != b->modes[i].height ||
            a->per_output_max_resources[i] != b->per_output_max_resources[i] ||
            a->per_output_max_bytes[i] != b->per_output_max_bytes[i] ||
            a->per_output_max_pages[i] != b->per_output_max_pages[i]) { return false; }
    }
    return true;
}

static bool mode_claim_valid(const struct vgpu_auth_rect_claim *mode)
{
    return mode->x < 8192u && mode->y < 8192u &&
           mode->width >= 64u && mode->width <= 8192u &&
           mode->height >= 64u && mode->height <= 8192u &&
           (uint64_t)mode->width * mode->height * 4u <= UINT64_C(16777216);
}

static bool two_output_scope_valid(const struct vgpu_auth_claims *claims)
{
    const struct vgpu_auth_two_output_claim *scope = &claims->two_output;
    if (scope->max_age_ms != VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS ||
        scope->max_outputs != VGPU_AUTH_TWO_OUTPUT_COUNT ||
        scope->output_count != VGPU_AUTH_TWO_OUTPUT_COUNT ||
        scope->scanout_ids[0] != 0 || scope->scanout_ids[1] != 1) { return false; }
    if (claims->operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY) {
        if (scope->edid_valid_mask || scope->resource_format ||
            scope->aggregate_max_resources || scope->aggregate_max_bytes ||
            scope->aggregate_max_pages || scope->command_mask) { return false; }
        for (size_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
            if (scope->modes[i].x || scope->modes[i].y || scope->modes[i].width ||
                scope->modes[i].height || scope->per_output_max_resources[i] ||
                scope->per_output_max_bytes[i] || scope->per_output_max_pages[i]) {
                return false;
            }
        }
        return true;
    }
    if (claims->operation != VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS ||
        scope->edid_valid_mask != 3u ||
        scope->resource_format != VGPU_AUTH_TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888 ||
        scope->per_output_max_resources[0] != 1 ||
        scope->per_output_max_resources[1] != 1 ||
        scope->per_output_max_bytes[0] != UINT64_C(16384) ||
        scope->per_output_max_bytes[1] != UINT64_C(16384) ||
        scope->per_output_max_pages[0] != 4 ||
        scope->per_output_max_pages[1] != 4 ||
        scope->aggregate_max_resources != 2 ||
        scope->aggregate_max_bytes != UINT64_C(32768) ||
        scope->aggregate_max_pages != 8 ||
        scope->command_mask != VGPU_AUTH_TWO_OUTPUT_COMMAND_MASK) { return false; }
    return mode_claim_valid(&scope->modes[0]) && mode_claim_valid(&scope->modes[1]);
}

static void set_error(enum vgpu_auth_error *error, enum vgpu_auth_error value)
{
    if (error) { *error = value; }
}

bool vgpu_auth_verify_once(struct vgpu_auth_session *session,
                           const uint8_t *frame, size_t frame_bytes,
                           const struct vgpu_auth_claims *expected,
                           struct vgpu_auth_claims *verified,
                           uint32_t age_ms,
                           enum vgpu_auth_error *error)
{
    struct vgpu_auth_claims claims = {0};
    size_t manifest_bytes;
    if (!session || session->attempted) {
        set_error(error, VGPU_AUTH_ERR_REPLAY);
        return false;
    }
    session->attempted = true;
    if (!frame || !expected || frame_bytes < VGPU_AUTH_HEADER_BYTES + VGPU_AUTH_SIGNATURE_BYTES ||
        frame_bytes > VGPU_AUTH_MAX_FRAME_BYTES) {
        set_error(error, VGPU_AUTH_ERR_LENGTH);
        return false;
    }
    if (memcmp(frame + OFF_MAGIC, "SYRA", 4) != 0) {
        set_error(error, VGPU_AUTH_ERR_LENGTH);
        return false;
    }
    uint16_t protocol_version = read_be16(frame + OFF_VERSION);
    if (protocol_version == VGPU_AUTH_VERSION || protocol_version == VGPU_AUTH_SCOPED_VERSION) {
        manifest_bytes = VGPU_AUTH_MANIFEST_BYTES;
    } else if (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION) {
        manifest_bytes = VGPU_AUTH_TWO_OUTPUT_MANIFEST_BYTES;
    } else {
        set_error(error, VGPU_AUTH_ERR_VERSION);
        return false;
    }
    if (frame_bytes != manifest_bytes + VGPU_AUTH_SIGNATURE_BYTES ||
        read_be16(frame + OFF_LENGTH) != frame_bytes) {
        set_error(error, VGPU_AUTH_ERR_LENGTH);
        return false;
    }
    if (crypto_ed25519_check(frame + manifest_bytes, trusted_public_key,
                             frame, manifest_bytes) != 0) {
        set_error(error, VGPU_AUTH_ERR_SIGNATURE);
        return false;
    }
    if (frame[OFF_RESERVED] != 0) {
        set_error(error, VGPU_AUTH_ERR_SCOPE);
        return false;
    }

    memcpy(claims.run_id, frame + OFF_RUN_ID, sizeof(claims.run_id));
    memcpy(claims.challenge, frame + OFF_CHALLENGE, sizeof(claims.challenge));
    memcpy(claims.profile_sha256, frame + OFF_PROFILE, sizeof(claims.profile_sha256));
    memcpy(claims.qemu_sha256, frame + OFF_QEMU, sizeof(claims.qemu_sha256));
    memcpy(claims.bios_sha256, frame + OFF_BIOS, sizeof(claims.bios_sha256));
    memcpy(claims.vga_rom_sha256, frame + OFF_VGA_ROM, sizeof(claims.vga_rom_sha256));
    memcpy(claims.iso_sha256, frame + OFF_ISO, sizeof(claims.iso_sha256));
    memcpy(claims.evidence_sha256, frame + OFF_EVIDENCE, sizeof(claims.evidence_sha256));
    read_device(frame + OFF_GPU, &claims.gpu);
    read_vga(frame + OFF_VGA, &claims.vga);
    read_framebuffer(frame + OFF_FRAMEBUFFER, &claims.framebuffer);
    if (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION) {
        read_two_output(frame + OFF_TWO_OUTPUT, &claims.two_output);
    }
    claims.protocol_version = protocol_version;
    claims.verifier_result = frame[OFF_RESULT];
    claims.operation = frame[OFF_OPERATION];

    if (memcmp(claims.run_id, expected->run_id, sizeof(claims.run_id)) != 0) {
        set_error(error, VGPU_AUTH_ERR_RUN_ID);
        return false;
    }
    if (all_zero(claims.challenge, sizeof(claims.challenge)) ||
        memcmp(claims.challenge, expected->challenge, sizeof(claims.challenge)) != 0) {
        set_error(error, VGPU_AUTH_ERR_CHALLENGE);
        return false;
    }
    if (memcmp(claims.profile_sha256, expected->profile_sha256, 32) != 0) {
        set_error(error, VGPU_AUTH_ERR_PROFILE);
        return false;
    }
    if (memcmp(claims.qemu_sha256, expected->qemu_sha256, 32) != 0) {
        set_error(error, VGPU_AUTH_ERR_QEMU);
        return false;
    }
    if (memcmp(claims.bios_sha256, expected->bios_sha256, 32) != 0 ||
        memcmp(claims.vga_rom_sha256, expected->vga_rom_sha256, 32) != 0) {
        set_error(error, VGPU_AUTH_ERR_FIRMWARE);
        return false;
    }
    if (!device_equal(&claims.gpu, &expected->gpu) ||
        !vga_equal(&claims.vga, &expected->vga)) {
        set_error(error, VGPU_AUTH_ERR_DEVICE);
        return false;
    }
    if (!framebuffer_equal(&claims.framebuffer, &expected->framebuffer)) {
        set_error(error, VGPU_AUTH_ERR_FRAMEBUFFER);
        return false;
    }
    bool version_scope_valid =
        (protocol_version == VGPU_AUTH_VERSION &&
         claims.operation == VGPU_AUTH_OPERATION_GPU_INIT_2D) ||
        (protocol_version == VGPU_AUTH_SCOPED_VERSION &&
         (claims.operation == VGPU_AUTH_OPERATION_GPU_RESOURCE_2D ||
          claims.operation == VGPU_AUTH_OPERATION_GPU_SCANOUT)) ||
        (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
         (claims.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY ||
          claims.operation == VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS));
    if (all_zero(claims.iso_sha256, sizeof(claims.iso_sha256)) ||
        all_zero(claims.evidence_sha256, sizeof(claims.evidence_sha256)) ||
        (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
         ((!all_zero(expected->iso_sha256, sizeof(expected->iso_sha256)) &&
           memcmp(claims.iso_sha256, expected->iso_sha256, sizeof(claims.iso_sha256)) != 0) ||
          (!all_zero(expected->evidence_sha256, sizeof(expected->evidence_sha256)) &&
           memcmp(claims.evidence_sha256, expected->evidence_sha256,
                  sizeof(claims.evidence_sha256)) != 0))) ||
        claims.verifier_result != VGPU_AUTH_RESULT_VERIFIED ||
        !version_scope_valid ||
        claims.protocol_version != expected->protocol_version ||
        claims.operation != expected->operation ||
        (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
         (!two_output_scope_valid(&claims) ||
          !two_output_equal(&claims.two_output, &expected->two_output)))) {
        set_error(error, VGPU_AUTH_ERR_SCOPE);
        return false;
    }
    if (protocol_version == VGPU_AUTH_TWO_OUTPUT_VERSION &&
        age_ms > claims.two_output.max_age_ms) {
        set_error(error, VGPU_AUTH_ERR_EXPIRED);
        return false;
    }
    session->accepted = true;
    if (verified) { *verified = claims; }
    set_error(error, VGPU_AUTH_OK);
    return true;
}

const char *vgpu_auth_error_name(enum vgpu_auth_error error)
{
    switch (error) {
    case VGPU_AUTH_OK: return "ok";
    case VGPU_AUTH_ERR_REPLAY: return "replay";
    case VGPU_AUTH_ERR_LENGTH: return "length";
    case VGPU_AUTH_ERR_VERSION: return "version";
    case VGPU_AUTH_ERR_SIGNATURE: return "signature";
    case VGPU_AUTH_ERR_RUN_ID: return "run-id";
    case VGPU_AUTH_ERR_CHALLENGE: return "challenge";
    case VGPU_AUTH_ERR_PROFILE: return "profile";
    case VGPU_AUTH_ERR_QEMU: return "qemu-identity";
    case VGPU_AUTH_ERR_FIRMWARE: return "firmware-identity";
    case VGPU_AUTH_ERR_DEVICE: return "device-identity";
    case VGPU_AUTH_ERR_FRAMEBUFFER: return "framebuffer-ownership";
    case VGPU_AUTH_ERR_SCOPE: return "scope";
    case VGPU_AUTH_ERR_EXPIRED: return "expired";
    }
    return "unknown";
}
