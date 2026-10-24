#ifndef SEYRIX_DISPLAY_H
#define SEYRIX_DISPLAY_H
#include <stdbool.h>
#include <stdint.h>
#include <seyrix/display_abi.h>

struct process;
struct syscall_frame;

struct display_mode_spec {
    uint32_t width, height, stride, format;
    uint32_t refresh_num, refresh_den;
};

struct display_output_spec {
    uint64_t stable_id, capabilities;
    uint32_t mode_count;
    struct display_mode_spec modes[DISPLAY_MAX_MODES];
};

struct display_device_spec {
    uint64_t stable_id, capabilities;
    uint32_t backend_type;
    const char *name;
};

struct display_submit_request {
    uint64_t session_handle, output_handle, buffer_handle;
    uint64_t mode_generation, sequence;
    uint32_t sync_policy;
    uint32_t width, height, stride, format;
    uint64_t byte_size;
    uint32_t page_count;
    /* Borrowed only for the synchronous submit callback. The core keeps the
     * pages allocated and the buffer QUEUED until explicit safe release. */
    const uint64_t *page_physical;
};

/* Driver callbacks run without the Display Core lock held. Completion must
 * report old-buffer release explicitly; command completion alone is not safe
 * evidence that an active scanout buffer can be reused. */
struct display_backend_ops {
    int64_t (*validate_mode)(void *context, uint64_t output_handle,
                             uint64_t mode_handle, const struct display_mode_spec *mode);
    int64_t (*prepare_buffer)(void *context, uint64_t output_handle,
                              uint32_t width, uint32_t height, uint32_t stride,
                              uint32_t format, uint64_t byte_size);
    int64_t (*submit)(void *context, const struct display_submit_request *request);
    int64_t (*quiesce_session)(void *context, uint64_t session_handle);
};

struct display_backend_completion {
    uint64_t session_handle, output_handle, buffer_handle;
    /* Guest backing whose reuse is now proven safe. A backend's host resource
     * may be destroyed separately and is never represented by this handle. */
    uint64_t released_buffer_handle;
    uint64_t mode_generation, sequence;
    int64_t status;
    bool active, safe_to_reuse;
};

void display_init(void);
int64_t display_syscall(struct syscall_frame *frame, struct process *process);
void display_cleanup(uint64_t pid);
bool display_reap(uint64_t pid);

/* Backend registration is internal kernel API. No display backend is selected
 * by normal production builds. */
int64_t display_register_device(const struct display_device_spec *device,
                                const struct display_backend_ops *ops, void *context,
                                uint64_t *device_handle);
int64_t display_register_output(uint64_t device_handle,
                                const struct display_output_spec *output,
                                uint64_t *output_handle);
/* Publish a backend and its first output as one Display Core state change. */
int64_t display_register_device_output(const struct display_device_spec *device,
                                       const struct display_backend_ops *ops, void *context,
                                       const struct display_output_spec *output,
                                       uint64_t *device_handle, uint64_t *output_handle);
/* Atomically publish a device and a bounded set of its outputs. */
int64_t display_register_device_outputs(const struct display_device_spec *device,
                                       const struct display_backend_ops *ops, void *context,
                                       const struct display_output_spec *outputs,
                                       uint32_t output_count, uint64_t *device_handle,
                                       uint64_t *output_handles);
int64_t display_backend_complete(const struct display_backend_completion *completion);
int64_t display_backend_output_changed(uint64_t output_handle, bool connected);
/* Device reset or shared transport failure invalidates every output together. */
int64_t display_backend_device_failed(uint64_t device_handle);

#ifdef SEYRIX_DISPLAY_TEST
void display_test_boot(void);
void display_test_force_next_generation(uint8_t type, uint32_t slot, uint32_t generation);
void display_test_registration_counts(uint32_t *device_count, uint32_t *output_count);
bool display_test_output_bytes(uint64_t output_handle, uint64_t *bytes_used);
#endif
#ifdef SEYRIX_VIRTIO_GPU_TEST
int64_t display_virtio_gpu_test_run(uint64_t output_handle);
#endif
#endif
