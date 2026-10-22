#ifndef SEYRIX_VIRTIO_GPU_PROTOCOL_H
#define SEYRIX_VIRTIO_GPU_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Wire definitions audited against OASIS VIRTIO 1.4, clauses 2.7, 4.1 and 5.7. */
#define VGPU_DEVICE_ID 16u
#define VGPU_PCI_VENDOR_ID 0x1af4u
#define VGPU_PCI_DEVICE_ID 0x1050u

#define VGPU_F_VIRGL (UINT64_C(1) << 0)
#define VGPU_F_EDID (UINT64_C(1) << 1)
#define VGPU_F_RESOURCE_UUID (UINT64_C(1) << 2)
#define VGPU_F_RESOURCE_BLOB (UINT64_C(1) << 3)
#define VGPU_F_CONTEXT_INIT (UINT64_C(1) << 4)
#define VGPU_F_BLOB_ALIGNMENT (UINT64_C(1) << 5)
#define VIRTIO_F_VERSION_1 (UINT64_C(1) << 32)

#define VGPU_QUEUE_CONTROL 0u
#define VGPU_QUEUE_CURSOR 1u
#define VGPU_QUEUE_SIZE 2u
#define VGPU_MAX_SCANOUTS 16u
#define VGPU_MAX_EDID_BYTES 1024u
#define VGPU_EDID_RESPONSE_BYTES 1056u
#define VGPU_DISPLAY_INFO_RESPONSE_BYTES 408u
#define VGPU_MAX_BACKING_PAGES 1280u
#define VGPU_ATTACH_REQUEST_MAX_BYTES (32u + VGPU_MAX_BACKING_PAGES * 16u)

#define VGPU_FLAG_FENCE 1u
#define VGPU_FLAG_INFO_RING_IDX 2u

#define VGPU_CMD_GET_DISPLAY_INFO 0x0100u
#define VGPU_CMD_RESOURCE_CREATE_2D 0x0101u
#define VGPU_CMD_RESOURCE_UNREF 0x0102u
#define VGPU_CMD_SET_SCANOUT 0x0103u
#define VGPU_CMD_RESOURCE_FLUSH 0x0104u
#define VGPU_CMD_TRANSFER_TO_HOST_2D 0x0105u
#define VGPU_CMD_RESOURCE_ATTACH_BACKING 0x0106u
#define VGPU_CMD_RESOURCE_DETACH_BACKING 0x0107u
#define VGPU_CMD_GET_EDID 0x010au

#define VGPU_RESP_OK_NODATA 0x1100u
#define VGPU_RESP_OK_DISPLAY_INFO 0x1101u
#define VGPU_RESP_OK_EDID 0x1104u
#define VGPU_RESP_ERR_FIRST 0x1200u
#define VGPU_RESP_ERR_UNSPEC 0x1200u
#define VGPU_RESP_ERR_OUT_OF_MEMORY 0x1201u
#define VGPU_RESP_ERR_INVALID_SCANOUT_ID 0x1202u
#define VGPU_RESP_ERR_INVALID_RESOURCE_ID 0x1203u
#define VGPU_RESP_ERR_INVALID_CONTEXT_ID 0x1204u
#define VGPU_RESP_ERR_INVALID_PARAMETER 0x1205u
#define VGPU_RESP_ERR_LAST 0x1205u

#define VGPU_FORMAT_B8G8R8A8_UNORM 1u
#define VGPU_FORMAT_B8G8R8X8_UNORM 2u
#define VGPU_FORMAT_A8R8G8B8_UNORM 3u
#define VGPU_FORMAT_X8R8G8B8_UNORM 4u
#define VGPU_FORMAT_R8G8B8A8_UNORM 67u
#define VGPU_FORMAT_X8B8G8R8_UNORM 68u
#define VGPU_FORMAT_A8B8G8R8_UNORM 121u
#define VGPU_FORMAT_R8G8B8X8_UNORM 134u

#define VGPU_PCI_CAP_VENDOR 0x09u
#define VGPU_PCI_CAP_COMMON 1u
#define VGPU_PCI_CAP_NOTIFY 2u
#define VGPU_PCI_CAP_ISR 3u
#define VGPU_PCI_CAP_DEVICE 4u

#define VGPU_STATUS_ACKNOWLEDGE 1u
#define VGPU_STATUS_DRIVER 2u
#define VGPU_STATUS_DRIVER_OK 4u
#define VGPU_STATUS_FEATURES_OK 8u
#define VGPU_STATUS_DEVICE_NEEDS_RESET 64u
#define VGPU_STATUS_FAILED 128u

#define VGPU_DESC_F_NEXT 1u
#define VGPU_DESC_F_WRITE 2u
#define VGPU_AVAIL_F_NO_INTERRUPT 1u

_Static_assert(VGPU_DEVICE_ID == 16u, "VirtIO GPU device id");
_Static_assert(VGPU_PCI_VENDOR_ID == 0x1af4u && VGPU_PCI_DEVICE_ID == 0x1050u,
               "VirtIO GPU modern PCI identity");
_Static_assert(VGPU_F_VIRGL == (UINT64_C(1) << 0) &&
               VGPU_F_EDID == (UINT64_C(1) << 1) &&
               VGPU_F_RESOURCE_UUID == (UINT64_C(1) << 2) &&
               VGPU_F_RESOURCE_BLOB == (UINT64_C(1) << 3) &&
               VGPU_F_CONTEXT_INIT == (UINT64_C(1) << 4) &&
               VGPU_F_BLOB_ALIGNMENT == (UINT64_C(1) << 5) &&
               VIRTIO_F_VERSION_1 == (UINT64_C(1) << 32), "VirtIO GPU feature bits");
_Static_assert(VGPU_CMD_GET_DISPLAY_INFO == 0x0100u &&
               VGPU_CMD_RESOURCE_CREATE_2D == 0x0101u &&
               VGPU_CMD_RESOURCE_UNREF == 0x0102u &&
               VGPU_CMD_SET_SCANOUT == 0x0103u &&
               VGPU_CMD_RESOURCE_FLUSH == 0x0104u &&
               VGPU_CMD_TRANSFER_TO_HOST_2D == 0x0105u &&
               VGPU_CMD_RESOURCE_ATTACH_BACKING == 0x0106u &&
               VGPU_CMD_RESOURCE_DETACH_BACKING == 0x0107u &&
               VGPU_CMD_GET_EDID == 0x010au, "VirtIO GPU command values");
_Static_assert(VGPU_RESP_OK_NODATA == 0x1100u &&
               VGPU_RESP_OK_DISPLAY_INFO == 0x1101u &&
               VGPU_RESP_OK_EDID == 0x1104u &&
               VGPU_RESP_ERR_FIRST == 0x1200u &&
               VGPU_RESP_ERR_LAST == 0x1205u, "VirtIO GPU response values");
_Static_assert(VGPU_FORMAT_B8G8R8X8_UNORM == 2u, "VirtIO GPU XRGB8888 mapping");
_Static_assert(VGPU_QUEUE_SIZE == 2u &&
               (VGPU_QUEUE_SIZE & (VGPU_QUEUE_SIZE - 1u)) == 0,
               "VirtIO split queue size must be a power of two");

struct __attribute__((packed)) vgpu_ctrl_hdr {
    uint32_t type;
    uint32_t flags;
    uint64_t fence_id;
    uint32_t ctx_id;
    uint8_t ring_idx;
    uint8_t padding[3];
};

struct __attribute__((packed)) vgpu_rect {
    uint32_t x, y, width, height;
};

struct __attribute__((packed)) vgpu_display_one {
    struct vgpu_rect rect;
    uint32_t enabled, flags;
};

struct __attribute__((packed)) vgpu_resp_display_info {
    struct vgpu_ctrl_hdr hdr;
    struct vgpu_display_one scanouts[VGPU_MAX_SCANOUTS];
};

struct __attribute__((packed)) vgpu_get_edid {
    struct vgpu_ctrl_hdr hdr;
    uint32_t scanout, padding;
};

struct __attribute__((packed)) vgpu_resp_edid {
    struct vgpu_ctrl_hdr hdr;
    uint32_t size, padding;
    uint8_t edid[VGPU_MAX_EDID_BYTES];
};

struct __attribute__((packed)) vgpu_resource_create_2d {
    struct vgpu_ctrl_hdr hdr;
    uint32_t resource_id, format, width, height;
};

struct __attribute__((packed)) vgpu_resource_unref {
    struct vgpu_ctrl_hdr hdr;
    uint32_t resource_id, padding;
};

struct __attribute__((packed)) vgpu_set_scanout {
    struct vgpu_ctrl_hdr hdr;
    struct vgpu_rect rect;
    uint32_t scanout_id, resource_id;
};

struct __attribute__((packed)) vgpu_resource_flush {
    struct vgpu_ctrl_hdr hdr;
    struct vgpu_rect rect;
    uint32_t resource_id, padding;
};

struct __attribute__((packed)) vgpu_transfer_to_host_2d {
    struct vgpu_ctrl_hdr hdr;
    struct vgpu_rect rect;
    uint64_t offset;
    uint32_t resource_id, padding;
};

struct __attribute__((packed)) vgpu_resource_attach_backing {
    struct vgpu_ctrl_hdr hdr;
    uint32_t resource_id, nr_entries;
};

struct __attribute__((packed)) vgpu_mem_entry {
    uint64_t addr;
    uint32_t length, padding;
};

struct __attribute__((packed)) vgpu_resource_detach_backing {
    struct vgpu_ctrl_hdr hdr;
    uint32_t resource_id, padding;
};

struct __attribute__((packed)) vgpu_pci_cap {
    uint8_t cap_vndr, cap_next, cap_len, cfg_type;
    uint8_t bar, id, padding[2];
    uint32_t offset, length;
};

struct __attribute__((packed)) vgpu_pci_notify_cap {
    struct vgpu_pci_cap cap;
    uint32_t notify_off_multiplier;
};

struct __attribute__((packed)) vgpu_common_cfg {
    uint32_t device_feature_select, device_feature;
    uint32_t driver_feature_select, driver_feature;
    uint16_t config_msix_vector, num_queues;
    uint8_t device_status, config_generation;
    uint16_t queue_select, queue_size, queue_msix_vector, queue_enable;
    uint16_t queue_notify_off;
    uint64_t queue_desc, queue_driver, queue_device;
    uint16_t queue_notify_data, queue_reset, admin_queue_index, admin_queue_num;
};

struct __attribute__((packed)) vgpu_config {
    uint32_t events_read, events_clear, num_scanouts, num_capsets, blob_alignment;
};

struct __attribute__((packed)) vgpu_virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags, next;
};

struct __attribute__((packed)) vgpu_virtq_avail {
    uint16_t flags, idx;
    uint16_t ring[VGPU_QUEUE_SIZE];
};

struct __attribute__((packed)) vgpu_virtq_used_elem {
    uint32_t id, len;
};

struct __attribute__((packed)) vgpu_virtq_used {
    uint16_t flags, idx;
    struct vgpu_virtq_used_elem ring[VGPU_QUEUE_SIZE];
};

enum vgpu_response_result {
    VGPU_RESPONSE_INVALID = 0,
    VGPU_RESPONSE_OK = 1,
    VGPU_RESPONSE_DEVICE_ERROR = 2
};

/* Verify the device-written response header, exact used length, fence and
 * response type. A generic command fence says nothing about physical VBlank. */
enum vgpu_response_result vgpu_validate_response(const void *response,
                                                 size_t response_capacity,
                                                 uint32_t used_length,
                                                 size_t expected_length,
                                                 uint32_t expected_type,
                                                 uint64_t fence_id,
                                                 uint32_t *response_type);
bool vgpu_validate_display_info(const struct vgpu_resp_display_info *response,
                                uint32_t used_length, uint64_t fence_id,
                                uint32_t num_scanouts);
bool vgpu_validate_edid(const struct vgpu_resp_edid *response,
                        uint32_t used_length, uint64_t fence_id);
bool vgpu_display_format(uint32_t display_format, uint32_t *virtio_format);
bool vgpu_negotiate_features(uint64_t offered, uint64_t *accepted);
bool vgpu_split_queue_max_valid(uint16_t maximum);
bool vgpu_build_control_chain(struct vgpu_virtq_desc descriptors[2],
                              uint64_t command_address, uint32_t command_length,
                              uint64_t response_address, uint32_t response_length);
enum vgpu_pci_cap_select_result {
    VGPU_PCI_CAP_IGNORED = 0,
    VGPU_PCI_CAP_SELECTED = 1,
    VGPU_PCI_CAP_DUPLICATE = 2
};
enum vgpu_pci_cap_select_result vgpu_select_pci_cap(
    struct vgpu_pci_cap selected[5], uint32_t *notify_multiplier,
    const struct vgpu_pci_cap *candidate, uint32_t candidate_notify_multiplier);

#define VGPU_ASSERT_SIZE(type, bytes) \
    _Static_assert(sizeof(struct type) == (bytes), #type " size mismatch")

VGPU_ASSERT_SIZE(vgpu_ctrl_hdr, 24);
_Static_assert(offsetof(struct vgpu_ctrl_hdr, fence_id) == 8, "gpu fence offset");
_Static_assert(offsetof(struct vgpu_ctrl_hdr, ctx_id) == 16, "gpu context offset");
_Static_assert(offsetof(struct vgpu_ctrl_hdr, ring_idx) == 20, "gpu ring offset");
VGPU_ASSERT_SIZE(vgpu_rect, 16);
VGPU_ASSERT_SIZE(vgpu_display_one, 24);
VGPU_ASSERT_SIZE(vgpu_resp_display_info, VGPU_DISPLAY_INFO_RESPONSE_BYTES);
_Static_assert(offsetof(struct vgpu_resp_display_info, scanouts) == 24, "display-info entries offset");
VGPU_ASSERT_SIZE(vgpu_get_edid, 32);
_Static_assert(offsetof(struct vgpu_get_edid, scanout) == 24, "get-edid scanout offset");
VGPU_ASSERT_SIZE(vgpu_resp_edid, VGPU_EDID_RESPONSE_BYTES);
_Static_assert(offsetof(struct vgpu_resp_edid, size) == 24, "EDID size offset");
_Static_assert(offsetof(struct vgpu_resp_edid, edid) == 32, "EDID data offset");
VGPU_ASSERT_SIZE(vgpu_resource_create_2d, 40);
_Static_assert(offsetof(struct vgpu_resource_create_2d, resource_id) == 24, "create resource id offset");
_Static_assert(offsetof(struct vgpu_resource_create_2d, format) == 28, "create format offset");
_Static_assert(offsetof(struct vgpu_resource_create_2d, width) == 32, "create width offset");
_Static_assert(offsetof(struct vgpu_resource_create_2d, height) == 36, "create height offset");
VGPU_ASSERT_SIZE(vgpu_resource_unref, 32);
_Static_assert(offsetof(struct vgpu_resource_unref, resource_id) == 24, "unref resource id offset");
VGPU_ASSERT_SIZE(vgpu_set_scanout, 48);
_Static_assert(offsetof(struct vgpu_set_scanout, rect) == 24, "set-scanout rect offset");
_Static_assert(offsetof(struct vgpu_set_scanout, scanout_id) == 40, "set-scanout id offset");
VGPU_ASSERT_SIZE(vgpu_resource_flush, 48);
_Static_assert(offsetof(struct vgpu_resource_flush, resource_id) == 40, "flush resource id offset");
VGPU_ASSERT_SIZE(vgpu_transfer_to_host_2d, 56);
_Static_assert(offsetof(struct vgpu_transfer_to_host_2d, offset) == 40, "transfer offset offset");
_Static_assert(offsetof(struct vgpu_transfer_to_host_2d, resource_id) == 48, "transfer resource id offset");
VGPU_ASSERT_SIZE(vgpu_resource_attach_backing, 32);
_Static_assert(offsetof(struct vgpu_resource_attach_backing, nr_entries) == 28, "attach entry count offset");
VGPU_ASSERT_SIZE(vgpu_mem_entry, 16);
_Static_assert(offsetof(struct vgpu_mem_entry, length) == 8, "backing entry length offset");
VGPU_ASSERT_SIZE(vgpu_resource_detach_backing, 32);
VGPU_ASSERT_SIZE(vgpu_pci_cap, 16);
_Static_assert(offsetof(struct vgpu_pci_cap, offset) == 8, "PCI capability offset field");
_Static_assert(offsetof(struct vgpu_pci_cap, length) == 12, "PCI capability length field");
VGPU_ASSERT_SIZE(vgpu_pci_notify_cap, 20);
_Static_assert(offsetof(struct vgpu_pci_notify_cap, notify_off_multiplier) == 16, "notify multiplier offset");
VGPU_ASSERT_SIZE(vgpu_common_cfg, 64);
_Static_assert(offsetof(struct vgpu_common_cfg, device_status) == 20, "common status offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_select) == 22, "common queue select offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_size) == 24, "common queue size offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_notify_off) == 30, "common queue notify offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_desc) == 32, "common queue_desc offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_driver) == 40, "common queue driver offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_device) == 48, "common queue device offset");
_Static_assert(offsetof(struct vgpu_common_cfg, queue_notify_data) == 56, "common queue_notify_data offset");
VGPU_ASSERT_SIZE(vgpu_config, 20);
_Static_assert(offsetof(struct vgpu_config, num_scanouts) == 8, "GPU scanout count offset");
VGPU_ASSERT_SIZE(vgpu_virtq_desc, 16);
_Static_assert(offsetof(struct vgpu_virtq_desc, flags) == 12, "virtqueue descriptor flags offset");
_Static_assert(offsetof(struct vgpu_virtq_desc, next) == 14, "virtqueue descriptor next offset");
VGPU_ASSERT_SIZE(vgpu_virtq_avail, 8);
_Static_assert(offsetof(struct vgpu_virtq_avail, ring) == 4, "available ring entries offset");
VGPU_ASSERT_SIZE(vgpu_virtq_used_elem, 8);
VGPU_ASSERT_SIZE(vgpu_virtq_used, 20);
_Static_assert(offsetof(struct vgpu_virtq_used, ring) == 4, "used ring entries offset");

#endif
