#ifndef SEYRIX_DISPLAY_ABI_H
#define SEYRIX_DISPLAY_ABI_H
#include <stdint.h>

#define SEYRIX_SYS_DISPLAY 26u
#define DISPLAY_ABI_VERSION 1u
#define DISPLAY_ABI_VERSION_2 2u
#define DISPLAY_HEADER_BYTES 8u
#define DISPLAY_MAX_STRUCT_BYTES 256u

#define DISPLAY_MAX_DEVICES 4u
#define DISPLAY_MAX_OUTPUTS 8u
#define DISPLAY_MAX_MODES 16u
#define DISPLAY_MAX_SESSIONS 4u
#define DISPLAY_MAX_BUFFERS_PER_SESSION 3u
#define DISPLAY_MAX_WIDTH 1280u
#define DISPLAY_MAX_HEIGHT 1024u
#define DISPLAY_MAX_BUFFER_BYTES (UINT64_C(5) * 1024u * 1024u)
#define DISPLAY_MAX_SESSION_BYTES (UINT64_C(10) * 1024u * 1024u)
#define DISPLAY_GLOBAL_BYTES (UINT64_C(16) * 1024u * 1024u)
#define DISPLAY_V1_MAX_OUTPUT_BYTES DISPLAY_GLOBAL_BYTES
#define DISPLAY_FREE_RESERVE_BYTES (UINT64_C(8) * 1024u * 1024u)
#define DISPLAY_V2_MAX_WIDTH 3840u
#define DISPLAY_V2_MAX_HEIGHT 2160u
#define DISPLAY_V2_MAX_STRIDE 16384u
#define DISPLAY_V2_MAX_BUFFER_BYTES (UINT64_C(32) * 1024u * 1024u)
#define DISPLAY_V2_MAX_SESSION_BYTES (UINT64_C(96) * 1024u * 1024u)
#define DISPLAY_V2_MAX_OUTPUT_BYTES DISPLAY_V2_MAX_SESSION_BYTES
/* Keep the v1 16 MiB account available; v1 + v2 account for 128 MiB total. */
#define DISPLAY_V2_GLOBAL_BYTES (UINT64_C(112) * 1024u * 1024u)
#define DISPLAY_TOTAL_GLOBAL_BYTES (DISPLAY_GLOBAL_BYTES + DISPLAY_V2_GLOBAL_BYTES)
#define DISPLAY_MAX_PENDING 8u
#define DISPLAY_EVENT_QUEUE_DEPTH 32u
#define DISPLAY_BACKEND_MOCK UINT32_C(0x4d4f434b)
#define DISPLAY_BACKEND_VIRTIO_GPU UINT32_C(0x56475055)

enum display_operation {
    DISPLAY_ENUM_DEVICES = 0,
    DISPLAY_ENUM_OUTPUTS = 1,
    DISPLAY_QUERY_OUTPUT = 2,
    DISPLAY_ENUM_MODES = 3,
    DISPLAY_QUERY_CAPS = 4,
    DISPLAY_SESSION_ACQUIRE = 5,
    DISPLAY_SESSION_RELEASE = 6,
    DISPLAY_BUFFER_CREATE = 7,
    DISPLAY_BUFFER_COPY = 8,
    DISPLAY_BUFFER_DESTROY = 9,
    DISPLAY_PRESENT = 10,
    DISPLAY_BUFFER_QUERY = 11,
    DISPLAY_EVENT_POLL = 12,
    DISPLAY_EVENT_WAIT = 13
};

enum display_handle_type {
    DISPLAY_HANDLE_DEVICE = 1,
    DISPLAY_HANDLE_OUTPUT = 2,
    DISPLAY_HANDLE_MODE = 3,
    DISPLAY_HANDLE_SESSION = 4,
    DISPLAY_HANDLE_BUFFER = 5
};

enum display_object_state {
    DISPLAY_STATE_READY = 1,
    DISPLAY_STATE_DISCONNECTED = 2,
    DISPLAY_STATE_CLOSING = 3,
    DISPLAY_STATE_UNCERTAIN = 4
};

enum display_pixel_format {
    DISPLAY_FORMAT_XRGB8888 = 1
};

enum display_sync_policy {
    DISPLAY_SYNC_IMMEDIATE = 0
};

enum display_capability {
    DISPLAY_CAP_COPY_SUBMIT = UINT64_C(1) << 0,
    DISPLAY_CAP_SYNCHRONIZED_PRESENT = UINT64_C(1) << 1,
    DISPLAY_CAP_VBLANK_EVENTS = UINT64_C(1) << 2,
    DISPLAY_CAP_HARDWARE_PAGE_FLIP = UINT64_C(1) << 3
};

enum display_buffer_state {
    DISPLAY_BUFFER_FREE = 0,
    DISPLAY_BUFFER_WRITING = 1,
    DISPLAY_BUFFER_READY = 2,
    DISPLAY_BUFFER_QUEUED = 3,
    DISPLAY_BUFFER_ACTIVE = 4,
    DISPLAY_BUFFER_RETIRED = 5,
    DISPLAY_BUFFER_UNCERTAIN = 6
};

enum display_event_type {
    DISPLAY_EVENT_PRESENT_COMPLETE = 1,
    DISPLAY_EVENT_BUFFER_RELEASED = 2,
    DISPLAY_EVENT_OUTPUT_DISCONNECTED = 3,
    DISPLAY_EVENT_DEVICE_RESET = 4,
    DISPLAY_EVENT_OVERFLOW = 5,
    DISPLAY_EVENT_ERROR = 6
};

/* Display-specific errors are returned as negative signed RAX values. */
enum display_error {
    DISPLAY_ERR_STALE = 1001,
    DISPLAY_ERR_NOTSUP = 1002,
    DISPLAY_ERR_DISCONNECTED = 1003,
    DISPLAY_ERR_TIMEOUT = 1004,
    DISPLAY_ERR_CANCELED = 1005,
    DISPLAY_ERR_UNCERTAIN = 1006
};

struct display_abi_header {
    uint32_t size;
    uint16_t version;
    uint16_t flags;
};

struct display_enum_device {
    struct display_abi_header header;
    uint32_t index, total;
    uint64_t handle;
    uint32_t state, backend_type;
    uint64_t stable_id;
    uint32_t output_count, reserved;
    uint64_t capabilities;
};

struct display_enum_output {
    struct display_abi_header header;
    uint64_t device_handle;
    uint32_t index, total;
    uint64_t handle;
    uint32_t state, format;
    uint64_t mode_handle, mode_generation;
    uint32_t width, height, stride, refresh_num, refresh_den, reserved;
    uint64_t capabilities, reserved2;
};

struct display_query_output {
    struct display_abi_header header;
    uint64_t handle;
    uint32_t state, format;
    uint64_t mode_generation, mode_handle;
    uint32_t width, height, stride, refresh_num, refresh_den, reserved;
    uint64_t capabilities, reserved2;
};

struct display_enum_mode {
    struct display_abi_header header;
    uint64_t output_handle;
    uint32_t index, total;
    uint64_t handle, mode_generation;
    uint32_t width, height, stride, format, refresh_num, refresh_den;
};

struct display_query_caps {
    struct display_abi_header header;
    uint64_t object_handle, capabilities;
    uint32_t max_width, max_height, max_stride, max_buffers;
    uint32_t max_pending, event_queue_depth;
    uint64_t max_buffer_bytes, reserved;
};

/* ABI v2 capabilities are a distinct layout. The v1 reserved field remains
 * untouched and retains its original meaning. Global v2 bytes are the v2
 * backing account; combined display backing is reported separately. */
struct display_query_caps_v2 {
    struct display_abi_header header;
    uint64_t object_handle, capabilities;
    uint32_t max_width, max_height, max_stride, max_buffers;
    uint32_t max_pending, event_queue_depth;
    uint32_t max_modes, max_sessions, max_total_buffers, page_size;
    uint64_t max_buffer_bytes, max_session_bytes, max_global_bytes;
    uint64_t max_combined_display_bytes, free_reserve_bytes;
};

struct display_session_acquire {
    struct display_abi_header header;
    uint64_t mode_handle, session_handle, mode_generation;
};

struct display_session_release {
    struct display_abi_header header;
};

struct display_buffer_create {
    struct display_abi_header header;
    uint32_t width, height, stride, format;
    uint64_t buffer_handle, byte_size;
};

struct display_buffer_copy {
    struct display_abi_header header;
    uint64_t buffer_handle, source_address, byte_size;
};

struct display_buffer_destroy {
    struct display_abi_header header;
    uint64_t buffer_handle;
};

struct display_present {
    struct display_abi_header header;
    uint64_t buffer_handle, mode_generation;
    uint32_t sync_policy, flags;
    uint64_t sequence;
};

struct display_buffer_query {
    struct display_abi_header header;
    uint64_t buffer_handle;
    uint32_t width, height, stride, format;
    uint64_t byte_size;
    uint32_t state, reserved;
    uint64_t sequence;
};

struct display_event {
    struct display_abi_header header;
    uint64_t timeout_ns, event_sequence, output_handle, mode_generation;
    uint64_t buffer_handle, presentation_sequence;
    uint32_t type, status, flags, reserved;
    uint64_t lost_count;
};

#ifdef __cplusplus
#define DISPLAY_ABI_ASSERT static_assert
#else
#define DISPLAY_ABI_ASSERT _Static_assert
#endif
DISPLAY_ABI_ASSERT(sizeof(struct display_abi_header) == 8, "Display header ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_enum_device) == 56, "Display device enumeration ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_enum_output) == 96, "Display output enumeration ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_query_output) == 80, "Display output query ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_enum_mode) == 64, "Display mode enumeration ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_query_caps) == 64, "Display capabilities ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_query_caps_v2) == 104, "Display v2 capabilities ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_session_acquire) == 32, "Display session acquire ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_session_release) == 8, "Display session release ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_buffer_create) == 40, "Display buffer create ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_buffer_copy) == 32, "Display buffer copy ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_buffer_destroy) == 16, "Display buffer destroy ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_present) == 40, "Display present ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_buffer_query) == 56, "Display buffer query ABI");
DISPLAY_ABI_ASSERT(sizeof(struct display_event) == 80, "Display event ABI");
#undef DISPLAY_ABI_ASSERT
#endif
