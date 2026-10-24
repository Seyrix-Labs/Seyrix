#ifndef SEYRIX_VIRTIO_GPU_AUTH_H
#define SEYRIX_VIRTIO_GPU_AUTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VGPU_AUTH_VERSION 1u
#define VGPU_AUTH_SCOPED_VERSION 2u
#define VGPU_AUTH_TWO_OUTPUT_VERSION 3u
#define VGPU_AUTH_HEADER_BYTES 8u
#define VGPU_AUTH_SIGNATURE_BYTES 64u
#define VGPU_AUTH_MANIFEST_BYTES 360u
#define VGPU_AUTH_FRAME_BYTES (VGPU_AUTH_MANIFEST_BYTES + VGPU_AUTH_SIGNATURE_BYTES)
#define VGPU_AUTH_MAX_FRAME_BYTES 512u
#define VGPU_AUTH_TWO_OUTPUT_MANIFEST_BYTES 445u
#define VGPU_AUTH_TWO_OUTPUT_FRAME_BYTES (VGPU_AUTH_TWO_OUTPUT_MANIFEST_BYTES + VGPU_AUTH_SIGNATURE_BYTES)
#define VGPU_AUTH_TWO_OUTPUT_MAX_AGE_MS 30000u
#define VGPU_AUTH_RESULT_VERIFIED 1u
#define VGPU_AUTH_OPERATION_GPU_INIT_2D 1u
#define VGPU_AUTH_OPERATION_GPU_RESOURCE_2D 2u
#define VGPU_AUTH_OPERATION_GPU_SCANOUT 3u
#define VGPU_AUTH_OPERATION_GPU_TWO_OUTPUT_DISCOVERY 4u
#define VGPU_AUTH_OPERATION_GPU_TWO_OUTPUTS 5u
#define VGPU_AUTH_TWO_OUTPUT_COUNT 2u
#define VGPU_AUTH_TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888 2u
#define VGPU_AUTH_TWO_OUTPUT_COMMAND_MASK UINT32_C(0x0000007f)

struct vgpu_auth_device_claim {
    uint16_t segment;
    uint8_t bus, device, function;
    uint16_t vendor_id, device_id;
    uint8_t class_code, subclass, prog_if;
    uint16_t command;
    uint64_t bar1_base, bar1_size, bar4_base, bar4_size;
};

struct vgpu_auth_vga_claim {
    uint16_t segment;
    uint8_t bus, device, function;
    uint16_t vendor_id, device_id;
    uint8_t class_code, subclass, prog_if;
    uint16_t command;
    uint64_t bar0_base, bar0_size;
};

struct vgpu_auth_framebuffer_claim {
    uint64_t physical, bytes;
    uint32_t width, height, pitch;
    uint16_t bpp;
    uint8_t selected_index, framebuffer_count, mapping_stable;
};

struct vgpu_auth_rect_claim {
    uint32_t x, y, width, height;
};

struct vgpu_auth_two_output_claim {
    uint32_t max_age_ms;
    uint8_t max_outputs, output_count;
    uint8_t scanout_ids[VGPU_AUTH_TWO_OUTPUT_COUNT];
    struct vgpu_auth_rect_claim modes[VGPU_AUTH_TWO_OUTPUT_COUNT];
    uint8_t edid_valid_mask;
    uint32_t resource_format;
    uint16_t per_output_max_resources[VGPU_AUTH_TWO_OUTPUT_COUNT];
    uint64_t per_output_max_bytes[VGPU_AUTH_TWO_OUTPUT_COUNT];
    uint16_t per_output_max_pages[VGPU_AUTH_TWO_OUTPUT_COUNT];
    uint16_t aggregate_max_resources;
    uint64_t aggregate_max_bytes;
    uint16_t aggregate_max_pages;
    uint32_t command_mask;
};

struct vgpu_auth_claims {
    uint16_t protocol_version;
    uint8_t run_id[16];
    uint8_t challenge[32];
    uint8_t profile_sha256[32];
    uint8_t qemu_sha256[32];
    uint8_t bios_sha256[32];
    uint8_t vga_rom_sha256[32];
    uint8_t iso_sha256[32];
    uint8_t evidence_sha256[32];
    struct vgpu_auth_device_claim gpu;
    struct vgpu_auth_vga_claim vga;
    struct vgpu_auth_framebuffer_claim framebuffer;
    struct vgpu_auth_two_output_claim two_output;
    uint8_t verifier_result;
    uint8_t operation;
};

struct vgpu_auth_session {
    bool attempted;
    bool accepted;
};

enum vgpu_auth_error {
    VGPU_AUTH_OK = 0,
    VGPU_AUTH_ERR_REPLAY,
    VGPU_AUTH_ERR_LENGTH,
    VGPU_AUTH_ERR_VERSION,
    VGPU_AUTH_ERR_SIGNATURE,
    VGPU_AUTH_ERR_RUN_ID,
    VGPU_AUTH_ERR_CHALLENGE,
    VGPU_AUTH_ERR_PROFILE,
    VGPU_AUTH_ERR_QEMU,
    VGPU_AUTH_ERR_FIRMWARE,
    VGPU_AUTH_ERR_DEVICE,
    VGPU_AUTH_ERR_FRAMEBUFFER,
    VGPU_AUTH_ERR_SCOPE,
    VGPU_AUTH_ERR_EXPIRED
};

/* The frame is a canonical big-endian manifest followed by an Ed25519
 * signature over all VGPU_AUTH_MANIFEST_BYTES.  The caller provides the
 * guest's independently observed run, challenge, profile, device and
 * framebuffer values.  The session accepts at most one frame, valid or not. */
bool vgpu_auth_verify_once(struct vgpu_auth_session *session,
                           const uint8_t *frame, size_t frame_bytes,
                           const struct vgpu_auth_claims *expected,
                           struct vgpu_auth_claims *verified,
                           uint32_t age_ms,
                           enum vgpu_auth_error *error);
/* Verify a detached host signature for a domain-separated control message. */
bool vgpu_auth_verify_detached(const uint8_t *message, size_t message_bytes,
                               const uint8_t signature[VGPU_AUTH_SIGNATURE_BYTES]);
const char *vgpu_auth_error_name(enum vgpu_auth_error error);

#endif
