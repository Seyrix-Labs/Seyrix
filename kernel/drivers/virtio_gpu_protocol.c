#include <seyrix/display_abi.h>
#include <seyrix/virtio_gpu_protocol.h>

static bool valid_header(const struct vgpu_ctrl_hdr *hdr, uint64_t fence_id)
{
    return hdr && hdr->flags == VGPU_FLAG_FENCE && hdr->fence_id == fence_id &&
           hdr->ctx_id == 0 && hdr->ring_idx == 0 &&
           hdr->padding[0] == 0 && hdr->padding[1] == 0 && hdr->padding[2] == 0;
}

enum vgpu_response_result vgpu_validate_response(const void *response,
                                                 size_t response_capacity,
                                                 uint32_t used_length,
                                                 size_t expected_length,
                                                 uint32_t expected_type,
                                                 uint64_t fence_id,
                                                 uint32_t *response_type)
{
    if (!response || response_capacity < sizeof(struct vgpu_ctrl_hdr) ||
        expected_length < sizeof(struct vgpu_ctrl_hdr) ||
        expected_length > response_capacity || used_length < sizeof(struct vgpu_ctrl_hdr)) {
        return VGPU_RESPONSE_INVALID;
    }
    const struct vgpu_ctrl_hdr *hdr = (const struct vgpu_ctrl_hdr *)response;
    if (response_type) { *response_type = hdr->type; }
    if (!valid_header(hdr, fence_id)) { return VGPU_RESPONSE_INVALID; }
    if (hdr->type >= VGPU_RESP_ERR_FIRST && hdr->type <= VGPU_RESP_ERR_LAST) {
        return used_length == sizeof(struct vgpu_ctrl_hdr) ?
               VGPU_RESPONSE_DEVICE_ERROR : VGPU_RESPONSE_INVALID;
    }
    if (hdr->type != expected_type || used_length != expected_length) {
        return VGPU_RESPONSE_INVALID;
    }
    return VGPU_RESPONSE_OK;
}

bool vgpu_validate_display_info(const struct vgpu_resp_display_info *response,
                                uint32_t used_length, uint64_t fence_id,
                                uint32_t num_scanouts)
{
    if (!response || num_scanouts == 0 || num_scanouts > VGPU_MAX_SCANOUTS ||
        vgpu_validate_response(response, sizeof(*response), used_length,
                               sizeof(*response), VGPU_RESP_OK_DISPLAY_INFO,
                               fence_id, 0) != VGPU_RESPONSE_OK) {
        return false;
    }
    bool have_enabled = false;
    for (uint32_t i = 0; i < VGPU_MAX_SCANOUTS; ++i) {
        const struct vgpu_display_one *scanout = &response->scanouts[i];
        if (scanout->enabled > 1) { return false; }
        if (i < num_scanouts && scanout->enabled) {
            uint64_t right = (uint64_t)scanout->rect.x + scanout->rect.width;
            uint64_t bottom = (uint64_t)scanout->rect.y + scanout->rect.height;
            if (!scanout->rect.width || !scanout->rect.height ||
                right > UINT32_MAX || bottom > UINT32_MAX) { return false; }
            have_enabled = true;
        }
    }
    return have_enabled;
}

bool vgpu_validate_edid(const struct vgpu_resp_edid *response,
                        uint32_t used_length, uint64_t fence_id)
{
    if (!response ||
        vgpu_validate_response(response, sizeof(*response), used_length,
                               sizeof(*response), VGPU_RESP_OK_EDID,
                               fence_id, 0) != VGPU_RESPONSE_OK ||
        response->padding != 0 || response->size < 128 ||
        response->size > VGPU_MAX_EDID_BYTES || (response->size % 128) != 0 ||
        response->edid[0] != 0x00 || response->edid[1] != 0xff ||
        response->edid[2] != 0xff || response->edid[3] != 0xff ||
        response->edid[4] != 0xff || response->edid[5] != 0xff ||
        response->edid[6] != 0xff || response->edid[7] != 0x00) {
        return false;
    }
    uint32_t edid_length = ((uint32_t)response->edid[126] + 1u) * 128u;
    if (edid_length > response->size || edid_length > VGPU_MAX_EDID_BYTES) { return false; }
    /* The size field bounds readable response bytes, not necessarily the
     * EDID's semantic length. QEMU advertises the 1024-byte buffer while the
     * base block's extension count determines how much EDID data is valid. */
    for (uint32_t block = 0; block < edid_length / 128u; ++block) {
        uint8_t sum = 0;
        for (uint32_t i = 0; i < 128; ++i) {
            sum = (uint8_t)(sum + response->edid[block * 128u + i]);
        }
        if (sum != 0) { return false; }
    }
    return true;
}

bool vgpu_display_format(uint32_t display_format, uint32_t *virtio_format)
{
    if (!virtio_format || display_format != DISPLAY_FORMAT_XRGB8888) { return false; }
    /* Seyrix XRGB8888 memory bytes are B,G,R,X on little-endian x86. */
    *virtio_format = VGPU_FORMAT_B8G8R8X8_UNORM;
    return true;
}

bool vgpu_negotiate_features(uint64_t offered, uint64_t *accepted)
{
    if (!accepted || !(offered & VIRTIO_F_VERSION_1)) { return false; }
    *accepted = VIRTIO_F_VERSION_1 | (offered & VGPU_F_EDID);
    return true;
}

bool vgpu_split_queue_max_valid(uint16_t maximum)
{
    return maximum >= VGPU_QUEUE_SIZE && !(maximum & (maximum - 1));
}

bool vgpu_build_control_chain(struct vgpu_virtq_desc descriptors[2],
                              uint64_t command_address, uint32_t command_length,
                              uint64_t response_address, uint32_t response_length)
{
    if (!descriptors || !command_address || !response_address ||
        command_length < sizeof(struct vgpu_ctrl_hdr) ||
        response_length < sizeof(struct vgpu_ctrl_hdr)) { return false; }
    descriptors[0] = (struct vgpu_virtq_desc){
        .addr = command_address,
        .len = command_length,
        .flags = VGPU_DESC_F_NEXT,
        .next = 1
    };
    descriptors[1] = (struct vgpu_virtq_desc){
        .addr = response_address,
        .len = response_length,
        .flags = VGPU_DESC_F_WRITE
    };
    return true;
}

enum vgpu_pci_cap_select_result vgpu_select_pci_cap(
    struct vgpu_pci_cap selected[5], uint32_t *notify_multiplier,
    const struct vgpu_pci_cap *candidate, uint32_t candidate_notify_multiplier)
{
    if (!selected || !candidate || candidate->cap_vndr != VGPU_PCI_CAP_VENDOR ||
        candidate->cfg_type < VGPU_PCI_CAP_COMMON ||
        candidate->cfg_type > VGPU_PCI_CAP_DEVICE) {
        return VGPU_PCI_CAP_IGNORED;
    }

    uint32_t type = candidate->cfg_type;
    uint8_t minimum_cap_length = type == VGPU_PCI_CAP_NOTIFY ? 20 : 16;
    uint32_t minimum_region_length = type == VGPU_PCI_CAP_COMMON ? 56 :
                                     type == VGPU_PCI_CAP_NOTIFY ? 2 :
                                     type == VGPU_PCI_CAP_ISR ? 1 :
                                     (uint32_t)sizeof(struct vgpu_config);
    if (candidate->cap_len < minimum_cap_length || candidate->bar >= 6 ||
        candidate->length < minimum_region_length ||
        candidate->length > UINT32_MAX - candidate->offset) {
        return VGPU_PCI_CAP_IGNORED;
    }
    if (selected[type].cap_vndr) { return VGPU_PCI_CAP_DUPLICATE; }
    selected[type] = *candidate;
    if (type == VGPU_PCI_CAP_NOTIFY) {
        if (!notify_multiplier) {
            selected[type] = (struct vgpu_pci_cap){0};
            return VGPU_PCI_CAP_IGNORED;
        }
        *notify_multiplier = candidate_notify_multiplier;
    }
    return VGPU_PCI_CAP_SELECTED;
}
