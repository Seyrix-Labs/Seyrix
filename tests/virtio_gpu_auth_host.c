#include <seyrix/virtio_gpu_auth.h>
#include <seyrix/memory.h>
#include "monocypher-ed25519.h"

__declspec(dllexport) void vgpu_auth_host_derive_public(const uint8_t seed[32], uint8_t public_key[32])
{
    uint8_t local_seed[32], secret_key[64];
    memcpy(local_seed, seed, sizeof(local_seed));
    crypto_ed25519_key_pair(secret_key, public_key, local_seed);
    crypto_wipe(secret_key, sizeof(secret_key));
    crypto_wipe(local_seed, sizeof(local_seed));
}

__declspec(dllexport) void vgpu_auth_host_sign(const uint8_t seed[32], const uint8_t *message,
                                               size_t message_bytes, uint8_t signature[64])
{
    uint8_t local_seed[32], secret_key[64], public_key[32];
    memcpy(local_seed, seed, sizeof(local_seed));
    crypto_ed25519_key_pair(secret_key, public_key, local_seed);
    crypto_ed25519_sign(signature, secret_key, message, message_bytes);
    crypto_wipe(secret_key, sizeof(secret_key));
    crypto_wipe(local_seed, sizeof(local_seed));
    crypto_wipe(public_key, sizeof(public_key));
}

#if defined(SEYRIX_VGPU_AUTH_HOST_TEST) || defined(SEYRIX_VGPU_AUTH_HOST_LIBRARY)
__declspec(dllexport) void vgpu_auth_host_trusted_public_key(uint8_t public_key[32])
{
#ifdef SEYRIX_VGPU_AUTH_HOST_TEST
    extern const uint8_t vgpu_auth_test_public_key_bytes[32];
#else
    extern const uint8_t vgpu_auth_host_trusted_public_key_bytes[32];
#define vgpu_auth_test_public_key_bytes vgpu_auth_host_trusted_public_key_bytes
#endif
    memcpy(public_key, vgpu_auth_test_public_key_bytes, 32);
#undef vgpu_auth_test_public_key_bytes
}
#endif

#if defined(SEYRIX_VGPU_AUTH_HOST_TEST) || defined(SEYRIX_VGPU_AUTH_HOST_VERIFY)
__declspec(dllexport) int vgpu_auth_host_verify_detached(
    const uint8_t *message, size_t message_bytes, const uint8_t signature[64])
{
    return vgpu_auth_verify_detached(message, message_bytes, signature) ? 1 : 0;
}
#endif

#ifdef SEYRIX_VGPU_AUTH_HOST_TEST
__declspec(dllexport) int vgpu_auth_host_rfc8032_test(void)
{
    static const uint8_t public_key[32] = {
        0xd7,0x5a,0x98,0x01,0x82,0xb1,0x0a,0xb7,0xd5,0x4b,0xfe,0xd3,0xc9,0x64,0x07,0x3a,
        0x0e,0xe1,0x72,0xf3,0xda,0xa6,0x23,0x25,0xaf,0x02,0x1a,0x68,0xf7,0x07,0x51,0x1a
    };
    static const uint8_t signature[64] = {
        0xe5,0x56,0x43,0x00,0xc3,0x60,0xac,0x72,0x90,0x86,0xe2,0xcc,0x80,0x6e,0x82,0x8a,
        0x84,0x87,0x7f,0x1e,0xb8,0xe5,0xd9,0x74,0xd8,0x73,0xe0,0x65,0x22,0x49,0x01,0x55,
        0x5f,0xb8,0x82,0x15,0x90,0xa3,0x3b,0xac,0xc6,0x1e,0x39,0x70,0x1c,0xf9,0xb4,0x6b,
        0xd2,0x5b,0xf5,0xf0,0x59,0x5b,0xbe,0x24,0x65,0x51,0x41,0x43,0x8e,0x7a,0x10,0x0b
    };
    return crypto_ed25519_check(signature, public_key, (const uint8_t *)"", 0) == 0 ? 0 : 1;
}
#endif

#if defined(SEYRIX_VGPU_AUTH_HOST_TEST) || defined(SEYRIX_VGPU_AUTH_HOST_VERIFY)
static uint16_t get_be16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t get_be32(const uint8_t *p)
{ return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t get_be64(const uint8_t *p) { return (uint64_t)get_be32(p) << 32 | get_be32(p + 4); }

static void expected_from_body(const uint8_t *p, struct vgpu_auth_claims *out)
{
    memset(out, 0, sizeof(*out));
    out->protocol_version = get_be16(p + 4);
    memcpy(out->run_id, p + 8, 16);
    memcpy(out->challenge, p + 24, 32);
    memcpy(out->profile_sha256, p + 56, 32);
    memcpy(out->qemu_sha256, p + 88, 32);
    memcpy(out->bios_sha256, p + 120, 32);
    memcpy(out->vga_rom_sha256, p + 152, 32);
    memcpy(out->iso_sha256, p + 184, 32);
    memcpy(out->evidence_sha256, p + 216, 32);
    const uint8_t *g = p + 248;
    out->gpu = (struct vgpu_auth_device_claim){
        .segment=get_be16(g),.bus=g[2],.device=g[3],.function=g[4],
        .vendor_id=get_be16(g+5),.device_id=get_be16(g+7),
        .class_code=g[9],.subclass=g[10],.prog_if=g[11],.command=get_be16(g+12),
        .bar1_base=get_be64(g+14),.bar1_size=get_be64(g+22),
        .bar4_base=get_be64(g+30),.bar4_size=get_be64(g+38)
    };
    const uint8_t *v = p + 294;
    out->vga = (struct vgpu_auth_vga_claim){
        .segment=get_be16(v),.bus=v[2],.device=v[3],.function=v[4],
        .vendor_id=get_be16(v+5),.device_id=get_be16(v+7),
        .class_code=v[9],.subclass=v[10],.prog_if=v[11],.command=get_be16(v+12),
        .bar0_base=get_be64(v+14),.bar0_size=get_be64(v+22)
    };
    const uint8_t *f = p + 324;
    out->framebuffer = (struct vgpu_auth_framebuffer_claim){
        .physical=get_be64(f),.bytes=get_be64(f+8),.width=get_be32(f+16),
        .height=get_be32(f+20),.pitch=get_be32(f+24),.bpp=get_be16(f+28),
        .selected_index=f[30],.framebuffer_count=f[31],.mapping_stable=f[32]
    };
    out->operation = p[359];
    if (get_be16(p + 4) == VGPU_AUTH_TWO_OUTPUT_VERSION) {
        const uint8_t *t = p + VGPU_AUTH_MANIFEST_BYTES;
        out->two_output.max_age_ms = get_be32(t);
        out->two_output.max_outputs = t[4];
        out->two_output.output_count = t[5];
        out->two_output.scanout_ids[0] = t[6];
        out->two_output.scanout_ids[1] = t[7];
        for (size_t i = 0; i < VGPU_AUTH_TWO_OUTPUT_COUNT; ++i) {
            const uint8_t *mode = t + 8 + i * 16;
            out->two_output.modes[i] = (struct vgpu_auth_rect_claim){
                .x=get_be32(mode),.y=get_be32(mode+4),
                .width=get_be32(mode+8),.height=get_be32(mode+12)
            };
        }
        out->two_output.edid_valid_mask = t[40];
        out->two_output.resource_format = get_be32(t + 41);
        out->two_output.per_output_max_resources[0] = get_be16(t + 45);
        out->two_output.per_output_max_resources[1] = get_be16(t + 47);
        out->two_output.per_output_max_bytes[0] = get_be64(t + 49);
        out->two_output.per_output_max_bytes[1] = get_be64(t + 57);
        out->two_output.per_output_max_pages[0] = get_be16(t + 65);
        out->two_output.per_output_max_pages[1] = get_be16(t + 67);
        out->two_output.aggregate_max_resources = get_be16(t + 69);
        out->two_output.aggregate_max_bytes = get_be64(t + 71);
        out->two_output.aggregate_max_pages = get_be16(t + 79);
        out->two_output.command_mask = get_be32(t + 81);
    }
}

__declspec(dllexport) int vgpu_auth_host_verify_frame(const uint8_t *frame, size_t frame_bytes,
                                                       const uint8_t *expected_body, int second_attempt,
                                                       uint32_t age_ms,
                                                       int *accepted, int *error)
{
    struct vgpu_auth_claims expected, verified;
    struct vgpu_auth_session session = {0};
    enum vgpu_auth_error result = VGPU_AUTH_ERR_LENGTH;
    if (!expected_body || !accepted || !error) { return -1; }
    expected_from_body(expected_body, &expected);
    *accepted = vgpu_auth_verify_once(&session, frame, frame_bytes, &expected,
                                      &verified, age_ms, &result) ? 1 : 0;
    if (*accepted && second_attempt) {
        *accepted = vgpu_auth_verify_once(&session, frame, frame_bytes, &expected,
                                          &verified, age_ms, &result) ? 1 : 0;
    }
    *error = (int)result;
    return 0;
}
#endif
