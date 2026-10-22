#include <seyrix/display_abi.h>
#include <seyrix/virtio_gpu_protocol.h>

#define CHECK(expression) do { if (!(expression)) { return __LINE__; } } while (0)

void *memset(void *destination, int value, size_t length)
{
    uint8_t *bytes = (uint8_t *)destination;
    for (size_t i = 0; i < length; ++i) { bytes[i] = (uint8_t)value; }
    return destination;
}

static void init_hdr(struct vgpu_ctrl_hdr *hdr, uint32_t type, uint64_t fence)
{
    *hdr = (struct vgpu_ctrl_hdr){.type=type, .flags=VGPU_FLAG_FENCE, .fence_id=fence};
}

static void finish_edid_checksum(uint8_t *block)
{
    uint8_t sum = 0;
    block[127] = 0;
    for (uint32_t i = 0; i < 127; ++i) { sum = (uint8_t)(sum + block[i]); }
    block[127] = (uint8_t)(0u - sum);
}

__declspec(dllexport) int virtio_gpu_protocol_host_test(void)
{
    CHECK(DISPLAY_ABI_VERSION == 1u && DISPLAY_ABI_VERSION_2 == 2u);
    CHECK(VGPU_MAX_BACKING_PAGES == DISPLAY_V2_MAX_BUFFER_BYTES / 4096u);
    CHECK(VGPU_ATTACH_REQUEST_MAX_BYTES == 32u + 8192u * sizeof(struct vgpu_mem_entry));
    CHECK(VGPU_ATTACH_REQUEST_MAX_BYTES <= 33u * 4096u &&
          VGPU_ATTACH_REQUEST_MAX_BYTES > 32u * 4096u);

    struct vgpu_ctrl_hdr response = {0};
    uint32_t response_type = 0;
    init_hdr(&response, VGPU_RESP_OK_NODATA, 7);
    CHECK(vgpu_validate_response(&response, sizeof(response), sizeof(response),
          sizeof(response), VGPU_RESP_OK_NODATA, 7, &response_type) == VGPU_RESPONSE_OK);
    CHECK(response_type == VGPU_RESP_OK_NODATA);
    CHECK(vgpu_validate_response(&response, sizeof(response), 23, sizeof(response),
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 25,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_DISPLAY_INFO, 7, 0) == VGPU_RESPONSE_INVALID);
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 8, 0) == VGPU_RESPONSE_INVALID);
    response.flags = 0;
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    response.flags = VGPU_FLAG_FENCE;
    response.ctx_id = 1;
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    response.ctx_id = 0;
    response.padding[1] = 1;
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);

    init_hdr(&response, VGPU_RESP_ERR_INVALID_PARAMETER, 7);
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_DEVICE_ERROR);
    CHECK(vgpu_validate_response(&response, sizeof(response), 25, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    response.type = VGPU_RESP_ERR_LAST + 1;
    CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
          VGPU_RESP_OK_NODATA, 7, 0) == VGPU_RESPONSE_INVALID);
    for (uint32_t error = VGPU_RESP_ERR_FIRST; error <= VGPU_RESP_ERR_LAST; ++error) {
        response.type = error;
        CHECK(vgpu_validate_response(&response, sizeof(response), 24, 24,
              VGPU_RESP_OK_NODATA, 7, &response_type) == VGPU_RESPONSE_DEVICE_ERROR);
        CHECK(response_type == error);
    }

    struct vgpu_resp_display_info info = {0};
    init_hdr(&info.hdr, VGPU_RESP_OK_DISPLAY_INFO, 9);
    info.scanouts[0].enabled = 1;
    info.scanouts[0].rect.width = 640;
    info.scanouts[0].rect.height = 480;
    CHECK(vgpu_validate_display_info(&info, sizeof(info), 9, 1));
    CHECK(!vgpu_validate_display_info(&info, sizeof(info) - 1, 9, 1));
    CHECK(!vgpu_validate_display_info(&info, sizeof(info), 9, 0));
    CHECK(!vgpu_validate_display_info(&info, sizeof(info), 9, VGPU_MAX_SCANOUTS + 1));
    info.scanouts[0].enabled = 2;
    CHECK(!vgpu_validate_display_info(&info, sizeof(info), 9, 1));
    info.scanouts[0].enabled = 1;
    info.scanouts[0].rect.width = 0;
    CHECK(!vgpu_validate_display_info(&info, sizeof(info), 9, 1));
    info.scanouts[0].rect.width = UINT32_MAX;
    info.scanouts[0].rect.x = 1;
    CHECK(!vgpu_validate_display_info(&info, sizeof(info), 9, 1));

    struct vgpu_resp_edid edid = {0};
    init_hdr(&edid.hdr, VGPU_RESP_OK_EDID, 11);
    edid.size = 128;
    edid.edid[0] = 0x00;
    for (uint32_t i = 1; i < 7; ++i) { edid.edid[i] = 0xff; }
    edid.edid[7] = 0x00;
    finish_edid_checksum(edid.edid);
    CHECK(vgpu_validate_edid(&edid, sizeof(edid), 11));
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid) - 1, 11));
    edid.edid[127]++;
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid), 11));
    edid.edid[127]--;
    edid.edid[126] = 1;
    finish_edid_checksum(edid.edid);
    finish_edid_checksum(edid.edid + 128);
    edid.size = VGPU_MAX_EDID_BYTES; /* QEMU advertises the full fixed response buffer. */
    CHECK(vgpu_validate_edid(&edid, sizeof(edid), 11));
    edid.edid[255]++;
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid), 11));
    edid.edid[255]--;
    edid.size = 128; /* The EDID extension count cannot exceed readable bytes. */
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid), 11));
    edid.size = 129;
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid), 11));
    edid.size = VGPU_MAX_EDID_BYTES + 1;
    CHECK(!vgpu_validate_edid(&edid, sizeof(edid), 11));

    uint32_t format = 0;
    CHECK(vgpu_display_format(DISPLAY_FORMAT_XRGB8888, &format));
    CHECK(format == VGPU_FORMAT_B8G8R8X8_UNORM);
    CHECK(!vgpu_display_format(0, &format));
    CHECK(!vgpu_display_format(DISPLAY_FORMAT_XRGB8888, 0));

    uint64_t accepted = 0;
    uint64_t offered = VIRTIO_F_VERSION_1 | VGPU_F_EDID | VGPU_F_VIRGL |
                       VGPU_F_RESOURCE_UUID | VGPU_F_RESOURCE_BLOB |
                       VGPU_F_CONTEXT_INIT | VGPU_F_BLOB_ALIGNMENT | (UINT64_C(1) << 40);
    CHECK(vgpu_negotiate_features(offered, &accepted));
    CHECK(accepted == (VIRTIO_F_VERSION_1 | VGPU_F_EDID));
    CHECK(!vgpu_negotiate_features(VGPU_F_EDID, &accepted));
    CHECK(vgpu_negotiate_features(VIRTIO_F_VERSION_1, &accepted));
    CHECK(accepted == VIRTIO_F_VERSION_1);

    CHECK(vgpu_split_queue_max_valid(2));
    CHECK(vgpu_split_queue_max_valid(8));
    CHECK(vgpu_split_queue_max_valid(32768));
    CHECK(!vgpu_split_queue_max_valid(0));
    CHECK(!vgpu_split_queue_max_valid(1));
    CHECK(!vgpu_split_queue_max_valid(3));
    CHECK(!vgpu_split_queue_max_valid(UINT16_MAX));
    struct vgpu_virtq_desc chain[2] = {{0}};
    CHECK(vgpu_build_control_chain(chain, 0x1000, 24, 0x2000, 4096));
    CHECK(chain[0].addr == 0x1000 && chain[0].len == 24 &&
          chain[0].flags == VGPU_DESC_F_NEXT && chain[0].next == 1);
    CHECK(chain[1].addr == 0x2000 && chain[1].len == 4096 &&
          chain[1].flags == VGPU_DESC_F_WRITE && chain[1].next == 0);
    CHECK(!vgpu_build_control_chain(chain, 0, 24, 0x2000, 4096));
    CHECK(!vgpu_build_control_chain(chain, 0x1000, 23, 0x2000, 4096));

    struct vgpu_pci_cap selected[5] = {{0}};
    uint32_t notify_multiplier = 0;
    struct vgpu_pci_cap candidate = {
        .cap_vndr = VGPU_PCI_CAP_VENDOR,
        .cap_len = 24,
        .cfg_type = 0x7f,
        .bar = 0,
        .offset = 0x100,
        .length = 56
    };
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_IGNORED);
    candidate.cfg_type = VGPU_PCI_CAP_COMMON;
    candidate.bar = 6; /* OASIS requires reserved BAR capabilities to be ignored. */
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_IGNORED);
    candidate.bar = 0;
    candidate.cap_len = 15;
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_IGNORED);
    candidate.cap_len = 24; /* Larger cap_len values include padding and are accepted. */
    candidate.id = 0xff; /* The common capability does not define id. */
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_SELECTED);
    struct vgpu_pci_cap duplicate = candidate;
    duplicate.offset = 0x200;
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &duplicate, 0) ==
          VGPU_PCI_CAP_DUPLICATE);
    CHECK(selected[VGPU_PCI_CAP_COMMON].offset == 0x100);
    candidate.cfg_type = VGPU_PCI_CAP_NOTIFY;
    candidate.cap_len = 20;
    candidate.length = 2;
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0x1000) ==
          VGPU_PCI_CAP_SELECTED);
    CHECK(notify_multiplier == 0x1000);
    candidate.cfg_type = VGPU_PCI_CAP_DEVICE;
    candidate.cap_len = 16;
    candidate.length = 19;
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_IGNORED);
    candidate.length = 20;
    candidate.offset = UINT32_MAX - 4;
    CHECK(vgpu_select_pci_cap(selected, &notify_multiplier, &candidate, 0) ==
          VGPU_PCI_CAP_IGNORED);
    return 0;
}
