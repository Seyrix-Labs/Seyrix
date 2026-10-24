#include <seyrix/display.h>
#include <seyrix/abi.h>
#include <seyrix/boot.h>
#include <seyrix/memory.h>
#include <seyrix/log.h>
#include <seyrix/panic.h>
#include <seyrix/pmm.h>
#include <seyrix/process.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/syscall.h>
#include <seyrix/time.h>
#include <seyrix/usercopy.h>
#include <stddef.h>

#define DISPLAY_PAGES_PER_BUFFER ((unsigned int)((DISPLAY_V2_MAX_BUFFER_BYTES + PAGE_SIZE - 1) / PAGE_SIZE))
#define DISPLAY_SLOT_MASK UINT64_C(0x00ffffff)
#define DISPLAY_SESSION_NONE UINT32_MAX

struct display_mode {
    struct display_mode_spec spec;
};

struct display_device {
    bool used, retired;
    uint32_t generation, backend_type, output_count;
    uint64_t stable_id, capabilities;
    const struct display_backend_ops *ops;
    void *context;
};

struct display_output {
    bool used, retired, connected, uncertain;
    uint32_t generation, mode_generation, device_slot, mode_count, pending;
    uint32_t session_slot;
    uint64_t stable_id, capabilities, active_buffer, bytes_used;
    struct display_mode modes[DISPLAY_MAX_MODES];
};

struct display_buffer_event {
    struct display_event event;
};

struct display_session {
    bool used, retired, closing, uncertain, overflow_reported;
    uint32_t generation, output_slot, operations;
    uint16_t abi_version;
    uint64_t owner_pid, mode_generation, bytes_used;
    uint32_t event_head, event_count;
    uint64_t event_sequence, lost_events, waiter;
    bool event_reserved;
    uint64_t reserved_sequence;
    struct display_buffer_event events[DISPLAY_EVENT_QUEUE_DEPTH];
};

struct display_buffer {
    bool used, retired;
    uint32_t generation, session_slot, width, height, stride, format;
    uint32_t page_count, state;
    uint64_t byte_size, allocation_size, sequence;
    uint64_t pages[DISPLAY_PAGES_PER_BUFFER];
};

union display_request {
    uint64_t alignment[DISPLAY_MAX_STRUCT_BYTES / sizeof(uint64_t)];
    uint8_t bytes[DISPLAY_MAX_STRUCT_BYTES];
};

static struct display_device devices[DISPLAY_MAX_DEVICES];
static struct display_output outputs[DISPLAY_MAX_OUTPUTS];
static struct display_session sessions[DISPLAY_MAX_SESSIONS];
static struct display_buffer buffers[DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION];
static struct spinlock display_lock = SPINLOCK_INIT;
static uint64_t memory_used, memory_used_v1, memory_used_v2, next_submission_sequence = 1;
static uint32_t pending_submissions;

static int64_t release_session_storage(uint32_t session_index, uint32_t output_index);
static int64_t release_session(uint64_t handle, uint64_t pid, uint16_t version);

static irq_state lock_display(void) { return spin_lock_irqsave(&display_lock); }
static void unlock_display(irq_state flags) { spin_unlock_irqrestore(&display_lock, flags); }

static uint64_t make_handle(uint8_t type, uint32_t slot, uint32_t generation)
{
    return ((uint64_t)type << 56) | ((uint64_t)(slot & (uint32_t)DISPLAY_SLOT_MASK) << 32) | generation;
}

static uint8_t handle_type(uint64_t handle) { return (uint8_t)(handle >> 56); }
static uint32_t handle_slot(uint64_t handle) { return (uint32_t)((handle >> 32) & DISPLAY_SLOT_MASK); }
static uint32_t handle_generation(uint64_t handle) { return (uint32_t)handle; }

static uint32_t next_generation(uint32_t generation, bool *retired)
{
    if (generation == UINT32_MAX) {
        *retired = true;
        return 0;
    }
    return generation ? generation + 1 : 1;
}

static bool valid_mode_v1(const struct display_mode_spec *mode)
{
    uint64_t minimum_stride, bytes;
    if (!mode || !mode->width || mode->width > DISPLAY_MAX_WIDTH ||
        !mode->height || mode->height > DISPLAY_MAX_HEIGHT ||
        mode->format != DISPLAY_FORMAT_XRGB8888 ||
        mode->width > UINT32_MAX / 4u) { return false; }
    minimum_stride = (uint64_t)mode->width * 4u;
    if (mode->stride < minimum_stride || (mode->stride & 3u) ||
        (mode->refresh_num == 0) != (mode->refresh_den == 0)) { return false; }
    if ((uint64_t)mode->stride > UINT64_MAX / mode->height) { return false; }
    bytes = (uint64_t)mode->stride * mode->height;
    /* The byte cap takes precedence over dimensions, including padded stride. */
    return bytes <= DISPLAY_MAX_BUFFER_BYTES;
}

static bool valid_mode_v2(const struct display_mode_spec *mode)
{
    uint64_t minimum_stride, bytes;
    if (!mode || !mode->width || mode->width > DISPLAY_V2_MAX_WIDTH ||
        !mode->height || mode->height > DISPLAY_V2_MAX_HEIGHT ||
        mode->format != DISPLAY_FORMAT_XRGB8888 ||
        mode->width > UINT32_MAX / 4u) { return false; }
    minimum_stride = (uint64_t)mode->width * 4u;
    if (mode->stride < minimum_stride || mode->stride > DISPLAY_V2_MAX_STRIDE ||
        (mode->stride & 3u) || (mode->refresh_num == 0) != (mode->refresh_den == 0)) {
        return false;
    }
    if ((uint64_t)mode->stride > UINT64_MAX / mode->height) { return false; }
    bytes = (uint64_t)mode->stride * mode->height;
    return bytes <= DISPLAY_V2_MAX_BUFFER_BYTES;
}

static bool valid_mode_for_version(const struct display_mode_spec *mode, uint16_t version)
{
    return version == DISPLAY_ABI_VERSION ? valid_mode_v1(mode) :
           version == DISPLAY_ABI_VERSION_2 ? valid_mode_v2(mode) : false;
}

static uint64_t session_quota(uint16_t version)
{
    return version == DISPLAY_ABI_VERSION_2 ? DISPLAY_V2_MAX_SESSION_BYTES :
           DISPLAY_MAX_SESSION_BYTES;
}

static uint64_t global_quota(uint16_t version)
{
    return version == DISPLAY_ABI_VERSION_2 ? DISPLAY_V2_GLOBAL_BYTES : DISPLAY_GLOBAL_BYTES;
}

static uint32_t visible_mode_count(const struct display_output *output, uint16_t version)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < output->mode_count; ++i) {
        if (valid_mode_for_version(&output->modes[i].spec, version)) { ++count; }
    }
    return count;
}

static bool visible_mode_at(const struct display_output *output, uint16_t version,
                            uint32_t visible_index, uint32_t *mode_index)
{
    uint32_t seen = 0;
    for (uint32_t i = 0; i < output->mode_count; ++i) {
        if (!valid_mode_for_version(&output->modes[i].spec, version)) { continue; }
        if (seen++ == visible_index) { *mode_index = i; return true; }
    }
    return false;
}

static int decode_handle(uint64_t handle, uint8_t expected_type, uint32_t limit,
                         uint32_t *slot, uint32_t *generation)
{
    if (!handle || handle_type(handle) != expected_type) { return -SEYRIX_ERR_INVAL; }
    uint32_t decoded_slot = handle_slot(handle), decoded_generation = handle_generation(handle);
    if (decoded_slot >= limit || !decoded_generation) { return -DISPLAY_ERR_STALE; }
    *slot = decoded_slot;
    *generation = decoded_generation;
    return 0;
}

static int get_device_locked(uint64_t handle, uint32_t *index)
{
    uint32_t slot, generation;
    int rc = decode_handle(handle, DISPLAY_HANDLE_DEVICE, DISPLAY_MAX_DEVICES, &slot, &generation);
    if (rc) { return rc; }
    if (!devices[slot].used || devices[slot].generation != generation) { return -DISPLAY_ERR_STALE; }
    *index = slot; return 0;
}

static int get_output_locked(uint64_t handle, uint32_t *index)
{
    uint32_t slot, generation;
    int rc = decode_handle(handle, DISPLAY_HANDLE_OUTPUT, DISPLAY_MAX_OUTPUTS, &slot, &generation);
    if (rc) { return rc; }
    if (!outputs[slot].used || outputs[slot].generation != generation) { return -DISPLAY_ERR_STALE; }
    *index = slot; return 0;
}

static int get_session_locked(uint64_t handle, uint32_t *index)
{
    uint32_t slot, generation;
    int rc = decode_handle(handle, DISPLAY_HANDLE_SESSION, DISPLAY_MAX_SESSIONS, &slot, &generation);
    if (rc) { return rc; }
    if (!sessions[slot].used || sessions[slot].generation != generation) { return -DISPLAY_ERR_STALE; }
    *index = slot; return 0;
}

static int get_buffer_locked(uint64_t handle, uint32_t *index)
{
    uint32_t slot, generation;
    int rc = decode_handle(handle, DISPLAY_HANDLE_BUFFER,
                           DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION,
                           &slot, &generation);
    if (rc) { return rc; }
    if (!buffers[slot].used || buffers[slot].generation != generation) { return -DISPLAY_ERR_STALE; }
    *index = slot; return 0;
}

static int get_mode_locked(uint64_t handle, uint32_t expected_output,
                           uint32_t *mode_index)
{
    uint32_t slot, generation;
    int rc = decode_handle(handle, DISPLAY_HANDLE_MODE,
                           DISPLAY_MAX_OUTPUTS * DISPLAY_MAX_MODES, &slot, &generation);
    if (rc) { return rc; }
    uint32_t output_index = slot / DISPLAY_MAX_MODES;
    uint32_t index = slot % DISPLAY_MAX_MODES;
    if (output_index != expected_output || !outputs[output_index].used ||
        outputs[output_index].mode_generation != generation ||
        index >= outputs[output_index].mode_count) { return -DISPLAY_ERR_STALE; }
    *mode_index = index; return 0;
}

static uint64_t device_handle(uint32_t slot)
{ return make_handle(DISPLAY_HANDLE_DEVICE, slot, devices[slot].generation); }
static uint64_t output_handle(uint32_t slot)
{ return make_handle(DISPLAY_HANDLE_OUTPUT, slot, outputs[slot].generation); }
static uint64_t session_handle(uint32_t slot)
{ return make_handle(DISPLAY_HANDLE_SESSION, slot, sessions[slot].generation); }
static uint64_t buffer_handle(uint32_t slot)
{ return make_handle(DISPLAY_HANDLE_BUFFER, slot, buffers[slot].generation); }
static uint64_t mode_handle(uint32_t output, uint32_t mode)
{
    return make_handle(DISPLAY_HANDLE_MODE, output * DISPLAY_MAX_MODES + mode,
                       outputs[output].mode_generation);
}

static int allocate_device_locked(uint32_t *slot)
{
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) {
        if (!devices[i].used && !devices[i].retired) {
            if (!devices[i].generation) { devices[i].generation = 1; }
            *slot = i; return 0;
        }
    }
    return -SEYRIX_ERR_NOSPC;
}

static int allocate_output_locked(uint32_t *slot)
{
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        if (!outputs[i].used && !outputs[i].retired) {
            if (!outputs[i].generation) { outputs[i].generation = 1; }
            *slot = i; return 0;
        }
    }
    return -SEYRIX_ERR_NOSPC;
}

static int allocate_session_locked(uint32_t *slot)
{
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) {
        if (!sessions[i].used && !sessions[i].retired) {
            if (!sessions[i].generation) { sessions[i].generation = 1; }
            *slot = i; return 0;
        }
    }
    return -SEYRIX_ERR_NOSPC;
}

static int allocate_buffer_locked(uint32_t session, uint32_t *slot)
{
    uint32_t first = session * DISPLAY_MAX_BUFFERS_PER_SESSION;
    uint32_t end = first + DISPLAY_MAX_BUFFERS_PER_SESSION;
    for (uint32_t i = first; i < end; ++i) {
        if (!buffers[i].used && !buffers[i].retired) {
            if (!buffers[i].generation) { buffers[i].generation = 1; }
            *slot = i; return 0;
        }
    }
    return -SEYRIX_ERR_NOSPC;
}

static bool zero_tail(const union display_request *request, uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; ++i) { if (request->bytes[i]) { return false; } }
    return true;
}

static int64_t request_read(uint64_t address, uint32_t expected_v1, uint32_t expected_v2,
                            union display_request *request, uint32_t *actual_size,
                            uint16_t *abi_version)
{
    struct display_abi_header header;
    uint32_t expected;
    if (!address || !usercopy_from(&header, address, sizeof(header))) { return -SEYRIX_ERR_FAULT; }
    if (header.version == DISPLAY_ABI_VERSION) { expected = expected_v1; }
    else if (header.version == DISPLAY_ABI_VERSION_2) { expected = expected_v2; }
    else { return -DISPLAY_ERR_NOTSUP; }
    if (!expected) { return -DISPLAY_ERR_NOTSUP; }
    if (header.size < expected || header.size > DISPLAY_MAX_STRUCT_BYTES ||
        header.size < DISPLAY_HEADER_BYTES || header.flags) { return -SEYRIX_ERR_INVAL; }
    memset(request, 0, sizeof(*request));
    if (!usercopy_from(request->bytes, address, header.size)) { return -SEYRIX_ERR_FAULT; }
    struct display_abi_header *copied = (struct display_abi_header *)request->bytes;
    if (copied->size != header.size || copied->version != header.version || copied->flags) {
        return -SEYRIX_ERR_INVAL;
    }
    if (!zero_tail(request, expected, header.size)) { return -SEYRIX_ERR_INVAL; }
    *actual_size = header.size;
    *abi_version = header.version;
    return 0;
}

static bool request_write(uint64_t address, uint32_t actual_size, union display_request *request)
{
    return usercopy_to(address, request->bytes, actual_size);
}

static void retire_buffer_locked(uint32_t slot)
{
    struct display_buffer *buffer = &buffers[slot];
    uint32_t generation = next_generation(buffer->generation, &buffer->retired);
    bool retired = buffer->retired;
    memset(buffer, 0, sizeof(*buffer));
    buffer->generation = generation; buffer->retired = retired;
}

static void event_fill(struct display_event *event, uint32_t type, int64_t status,
                       uint64_t output, uint64_t mode_generation, uint64_t buffer,
                       uint64_t sequence, uint64_t lost)
{
    memset(event, 0, sizeof(*event));
    event->header.size = sizeof(*event); event->header.version = DISPLAY_ABI_VERSION;
    event->output_handle = output; event->mode_generation = mode_generation;
    event->buffer_handle = buffer; event->presentation_sequence = sequence;
    event->type = type; event->status = status < 0 ? (uint32_t)(-status) : (uint32_t)status;
    event->lost_count = lost;
}

static void session_push_event_locked(uint32_t session_index, const struct display_event *event)
{
    struct display_session *session = &sessions[session_index];
    if (!session->used) { return; }
    if (session->event_sequence != UINT64_MAX) { ++session->event_sequence; }
    if (session->event_count == DISPLAY_EVENT_QUEUE_DEPTH || session->event_sequence == UINT64_MAX) {
        if (session->lost_events != UINT64_MAX) { ++session->lost_events; }
        session->uncertain = true;
        uint32_t output_index = session->output_slot;
        if (outputs[output_index].used) { outputs[output_index].uncertain = true; }
        return;
    }
    uint32_t tail = (session->event_head + session->event_count) % DISPLAY_EVENT_QUEUE_DEPTH;
    session->events[tail].event = *event;
    session->events[tail].event.event_sequence = session->event_sequence;
    ++session->event_count;
}

static uint64_t session_waiter_locked(uint32_t session_index)
{ return sessions[session_index].waiter; }

static uint64_t allocation_pages(uint64_t bytes)
{ return (bytes + PAGE_SIZE - 1) / PAGE_SIZE; }

static void free_buffer_pages(uint32_t slot)
{
    struct display_buffer *buffer = &buffers[slot];
    for (uint32_t i = 0; i < buffer->page_count; ++i) {
        if (buffer->pages[i] && !pmm_free_page(buffer->pages[i])) {
            kernel_panic("Display buffer page ownership");
        }
        buffer->pages[i] = 0;
    }
}

void display_init(void)
{
    irq_state flags = arch_irq_save();
    memset(devices, 0, sizeof(devices));
    memset(outputs, 0, sizeof(outputs));
    memset(sessions, 0, sizeof(sessions));
    memset(buffers, 0, sizeof(buffers));
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) { devices[i].generation = 1; }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        outputs[i].generation = 1; outputs[i].mode_generation = 1;
        outputs[i].session_slot = DISPLAY_SESSION_NONE;
    }
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) { sessions[i].generation = 1; }
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION; ++i) {
        buffers[i].generation = 1;
    }
    memory_used = 0; memory_used_v1 = 0; memory_used_v2 = 0;
    pending_submissions = 0; next_submission_sequence = 1;
    arch_irq_restore(flags);
}

int64_t display_register_device(const struct display_device_spec *device,
                                const struct display_backend_ops *ops, void *context,
                                uint64_t *handle)
{
    if (!device || !ops || !handle || !device->stable_id || !ops->validate_mode ||
        !ops->prepare_buffer || !ops->submit || !ops->quiesce_session) { return -SEYRIX_ERR_INVAL; }
    irq_state flags = lock_display();
    uint32_t slot;
    int rc = allocate_device_locked(&slot);
    if (!rc) {
        devices[slot].used = true; devices[slot].stable_id = device->stable_id;
        devices[slot].capabilities = device->capabilities | DISPLAY_CAP_COPY_SUBMIT;
        devices[slot].backend_type = device->backend_type;
        devices[slot].ops = ops; devices[slot].context = context;
        *handle = device_handle(slot);
    }
    unlock_display(flags);
    return rc;
}

int64_t display_register_output(uint64_t device, const struct display_output_spec *spec,
                                uint64_t *handle)
{
    if (!spec || !handle || !spec->stable_id || !spec->mode_count ||
        spec->mode_count > DISPLAY_MAX_MODES) { return -SEYRIX_ERR_INVAL; }
    for (uint32_t i = 0; i < spec->mode_count; ++i) {
        if (!valid_mode_v2(&spec->modes[i])) { return -SEYRIX_ERR_INVAL; }
    }
    irq_state flags = lock_display();
    uint32_t device_index, output_index;
    int rc = get_device_locked(device, &device_index);
    if (!rc) { rc = allocate_output_locked(&output_index); }
    if (!rc) {
        struct display_output *output = &outputs[output_index];
        output->used = true; output->connected = true;
        output->device_slot = device_index; output->stable_id = spec->stable_id;
        output->capabilities = spec->capabilities | DISPLAY_CAP_COPY_SUBMIT;
        output->mode_count = spec->mode_count; output->mode_generation = 1;
        output->session_slot = DISPLAY_SESSION_NONE;
        for (uint32_t i = 0; i < spec->mode_count; ++i) { output->modes[i].spec = spec->modes[i]; }
        ++devices[device_index].output_count;
        *handle = output_handle(output_index);
    }
    unlock_display(flags);
    return rc;
}

int64_t display_register_device_output(const struct display_device_spec *device,
                                       const struct display_backend_ops *ops, void *context,
                                       const struct display_output_spec *spec,
                                       uint64_t *device_out, uint64_t *output_out)
{
    if (!spec || !output_out) { return -SEYRIX_ERR_INVAL; }
    return display_register_device_outputs(device, ops, context, spec, 1,
                                           device_out, output_out);
}

int64_t display_register_device_outputs(const struct display_device_spec *device,
                                        const struct display_backend_ops *ops, void *context,
                                        const struct display_output_spec *specs,
                                        uint32_t output_count, uint64_t *device_out,
                                        uint64_t *output_out)
{
    if (!device || !ops || !specs || !device_out || !output_out || !device->stable_id ||
        !output_count || output_count > DISPLAY_MAX_OUTPUTS ||
        !ops->validate_mode || !ops->prepare_buffer || !ops->submit || !ops->quiesce_session) {
        return -SEYRIX_ERR_INVAL;
    }
    for (uint32_t i = 0; i < output_count; ++i) {
        if (!specs[i].stable_id || !specs[i].mode_count ||
            specs[i].mode_count > DISPLAY_MAX_MODES) { return -SEYRIX_ERR_INVAL; }
        for (uint32_t j = 0; j < specs[i].mode_count; ++j) {
            if (!valid_mode_v2(&specs[i].modes[j])) { return -SEYRIX_ERR_INVAL; }
        }
        for (uint32_t j = 0; j < i; ++j) {
            if (specs[j].stable_id == specs[i].stable_id) { return -SEYRIX_ERR_INVAL; }
        }
    }

    irq_state flags = lock_display();
    uint32_t device_index = UINT32_MAX;
    uint32_t output_indices[DISPLAY_MAX_OUTPUTS];
    uint32_t found_outputs = 0;
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) {
        if (!devices[i].used && !devices[i].retired) {
            device_index = i;
            break;
        }
    }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS && found_outputs < output_count; ++i) {
        if (!outputs[i].used && !outputs[i].retired) { output_indices[found_outputs++] = i; }
    }
    int rc = device_index == UINT32_MAX || found_outputs != output_count ?
        -SEYRIX_ERR_NOSPC : 0;
    if (!rc) {
        struct display_device *registered_device = &devices[device_index];
        if (!registered_device->generation) { registered_device->generation = 1; }
        registered_device->used = true;
        registered_device->stable_id = device->stable_id;
        registered_device->capabilities = device->capabilities | DISPLAY_CAP_COPY_SUBMIT;
        registered_device->backend_type = device->backend_type;
        registered_device->ops = ops;
        registered_device->context = context;
        registered_device->output_count = output_count;

        for (uint32_t i = 0; i < output_count; ++i) {
            uint32_t slot = output_indices[i];
            struct display_output *registered_output = &outputs[slot];
            if (!registered_output->generation) { registered_output->generation = 1; }
            registered_output->used = true;
            registered_output->connected = true;
            registered_output->device_slot = device_index;
            registered_output->stable_id = specs[i].stable_id;
            registered_output->capabilities = specs[i].capabilities | DISPLAY_CAP_COPY_SUBMIT;
            registered_output->mode_count = specs[i].mode_count;
            registered_output->mode_generation = 1;
            registered_output->session_slot = DISPLAY_SESSION_NONE;
            for (uint32_t j = 0; j < specs[i].mode_count; ++j) {
                registered_output->modes[j].spec = specs[i].modes[j];
            }
            output_out[i] = output_handle(slot);
        }
        *device_out = device_handle(device_index);
    }
    unlock_display(flags);
    return rc;
}

int64_t display_backend_output_changed(uint64_t handle, bool connected)
{
    uint64_t waiter = 0;
    irq_state flags = lock_display();
    uint32_t output_index;
    int rc = get_output_locked(handle, &output_index);
    if (!rc) {
        struct display_output *output = &outputs[output_index];
        if (output->connected == connected) { unlock_display(flags); return 0; }
        if (output->mode_generation == UINT32_MAX) {
            output->uncertain = true; output->connected = false;
            rc = -DISPLAY_ERR_UNCERTAIN;
        } else {
            ++output->mode_generation;
            output->connected = connected;
            if (!connected) {
                if (pending_submissions >= output->pending) { pending_submissions -= output->pending; }
                else { pending_submissions = 0; }
                output->pending = 0;
            }
            if (!connected && output->session_slot < DISPLAY_MAX_SESSIONS &&
                sessions[output->session_slot].used) {
                struct display_session *session = &sessions[output->session_slot];
                session->uncertain = true;
                waiter = session_waiter_locked(output->session_slot);
                struct display_event event;
                event_fill(&event, DISPLAY_EVENT_OUTPUT_DISCONNECTED, -DISPLAY_ERR_DISCONNECTED,
                           output_handle(output_index), output->mode_generation, 0, 0, 0);
                session_push_event_locked(output->session_slot, &event);
                for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION; ++i) {
                    if (buffers[i].used && buffers[i].session_slot == output->session_slot &&
                        (buffers[i].state == DISPLAY_BUFFER_ACTIVE ||
                         buffers[i].state == DISPLAY_BUFFER_QUEUED ||
                         buffers[i].state == DISPLAY_BUFFER_RETIRED)) {
                        buffers[i].state = DISPLAY_BUFFER_UNCERTAIN;
                    }
                }
                output->active_buffer = 0;
            }
        }
    }
    unlock_display(flags);
    if (waiter) { (void)thread_wake(waiter); }
    return rc;
}

int64_t display_backend_device_failed(uint64_t handle)
{
    uint64_t waiters[DISPLAY_MAX_OUTPUTS] = {0};
    uint32_t waiter_count = 0;
    irq_state flags = lock_display();
    uint32_t device_index;
    int rc = get_device_locked(handle, &device_index);
    if (!rc) {
        for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
            struct display_output *output = &outputs[i];
            if (!output->used || output->device_slot != device_index) { continue; }
            output->connected = false;
            output->uncertain = true;
            if (output->mode_generation != UINT32_MAX) { ++output->mode_generation; }
            if (pending_submissions >= output->pending) { pending_submissions -= output->pending; }
            else { pending_submissions = 0; }
            output->pending = 0;
            output->active_buffer = 0;
            if (output->session_slot >= DISPLAY_MAX_SESSIONS ||
                !sessions[output->session_slot].used) { continue; }
            uint32_t session_index = output->session_slot;
            struct display_session *session = &sessions[session_index];
            session->uncertain = true;
            uint64_t waiter = session_waiter_locked(session_index);
            if (waiter && waiter_count < DISPLAY_MAX_OUTPUTS) { waiters[waiter_count++] = waiter; }
            struct display_event event;
            event_fill(&event, DISPLAY_EVENT_DEVICE_RESET, -DISPLAY_ERR_UNCERTAIN,
                       output_handle(i), output->mode_generation, 0, 0, 0);
            session_push_event_locked(session_index, &event);
            for (uint32_t b = 0; b < DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION; ++b) {
                if (buffers[b].used && buffers[b].session_slot == session_index &&
                    (buffers[b].state == DISPLAY_BUFFER_ACTIVE ||
                     buffers[b].state == DISPLAY_BUFFER_QUEUED ||
                     buffers[b].state == DISPLAY_BUFFER_RETIRED)) {
                    buffers[b].state = DISPLAY_BUFFER_UNCERTAIN;
                }
            }
        }
    }
    unlock_display(flags);
    for (uint32_t i = 0; i < waiter_count; ++i) { (void)thread_wake(waiters[i]); }
    return rc;
}

int64_t display_backend_complete(const struct display_backend_completion *completion)
{
    if (!completion || !completion->session_handle || !completion->buffer_handle ||
        !completion->sequence) { return -SEYRIX_ERR_INVAL; }
    uint64_t waiter = 0;
    irq_state flags = lock_display();
    uint32_t session_index, buffer_index;
    int rc = get_session_locked(completion->session_handle, &session_index);
    if (!rc) { rc = get_buffer_locked(completion->buffer_handle, &buffer_index); }
    if (!rc) {
        struct display_session *session = &sessions[session_index];
        struct display_buffer *buffer = &buffers[buffer_index];
        struct display_output *output = &outputs[session->output_slot];
        if (buffer->session_slot != session_index || buffer->state != DISPLAY_BUFFER_QUEUED ||
            buffer->sequence != completion->sequence ||
            session->mode_generation != completion->mode_generation ||
            completion->output_handle != output_handle(session->output_slot)) {
            rc = -DISPLAY_ERR_STALE;
        } else {
            if (output->pending) { --output->pending; }
            if (pending_submissions) { --pending_submissions; }
            waiter = session->waiter;
            if (completion->status || !completion->active) {
                buffer->state = completion->safe_to_reuse ? DISPLAY_BUFFER_READY : DISPLAY_BUFFER_UNCERTAIN;
                if (!completion->safe_to_reuse) { session->uncertain = true; output->uncertain = true; }
                struct display_event event;
                int64_t status = completion->status ? completion->status : -DISPLAY_ERR_UNCERTAIN;
                event_fill(&event, DISPLAY_EVENT_ERROR, status, output_handle(session->output_slot),
                           session->mode_generation, completion->buffer_handle,
                           completion->sequence, 0);
                session_push_event_locked(session_index, &event);
                rc = status;
            } else {
                uint64_t old_handle = output->active_buffer;
                if (old_handle && old_handle != completion->buffer_handle) {
                    uint32_t old_index;
                    int old_rc = get_buffer_locked(old_handle, &old_index);
                    if (old_rc || buffers[old_index].session_slot != session_index ||
                        (completion->released_buffer_handle &&
                         completion->released_buffer_handle != old_handle)) {
                        buffer->state = DISPLAY_BUFFER_UNCERTAIN;
                        session->uncertain = true; output->uncertain = true;
                        rc = -DISPLAY_ERR_UNCERTAIN;
                    } else if (completion->released_buffer_handle == old_handle) {
                        buffers[old_index].state = DISPLAY_BUFFER_FREE;
                        struct display_event released;
                        event_fill(&released, DISPLAY_EVENT_BUFFER_RELEASED, 0,
                                   output_handle(session->output_slot), session->mode_generation,
                                   old_handle, buffers[old_index].sequence, 0);
                        session_push_event_locked(session_index, &released);
                    } else {
                        buffers[old_index].state = DISPLAY_BUFFER_RETIRED;
                    }
                } else if (completion->released_buffer_handle) {
                    rc = -DISPLAY_ERR_UNCERTAIN;
                    buffer->state = DISPLAY_BUFFER_UNCERTAIN;
                    session->uncertain = true; output->uncertain = true;
                }
                if (!rc) {
                    buffer->state = DISPLAY_BUFFER_ACTIVE;
                    buffer->sequence = completion->sequence;
                    output->active_buffer = completion->buffer_handle;
                    struct display_event event;
                    event_fill(&event, DISPLAY_EVENT_PRESENT_COMPLETE, 0,
                               output_handle(session->output_slot), session->mode_generation,
                               completion->buffer_handle, completion->sequence, 0);
                    session_push_event_locked(session_index, &event);
                } else {
                    struct display_event event;
                    event_fill(&event, DISPLAY_EVENT_ERROR, rc, output_handle(session->output_slot),
                               session->mode_generation, completion->buffer_handle,
                               completion->sequence, 0);
                    session_push_event_locked(session_index, &event);
                }
            }
        }
    }
    unlock_display(flags);
    if (waiter) { (void)thread_wake(waiter); }
    return rc;
}

static int64_t read_output_info(uint64_t handle, uint16_t version,
                                struct display_query_output *result)
{
    irq_state flags = lock_display();
    uint32_t output_index;
    int rc = get_output_locked(handle, &output_index);
    if (!rc) {
        struct display_output *output = &outputs[output_index];
        result->handle = handle;
        result->state = output->connected ? DISPLAY_STATE_READY : DISPLAY_STATE_DISCONNECTED;
        if (output->uncertain) { result->state = DISPLAY_STATE_UNCERTAIN; }
        result->mode_generation = output->mode_generation;
        result->capabilities = output->capabilities;
        uint32_t mode_index;
        result->mode_handle = 0;
        result->width = result->height = result->stride = result->format = 0;
        result->refresh_num = result->refresh_den = 0;
        if (visible_mode_at(output, version, 0, &mode_index)) {
            const struct display_mode_spec *mode = &output->modes[mode_index].spec;
            result->mode_handle = mode_handle(output_index, mode_index);
            result->width = mode->width; result->height = mode->height;
            result->stride = mode->stride; result->format = mode->format;
            result->refresh_num = mode->refresh_num; result->refresh_den = mode->refresh_den;
        }
    }
    unlock_display(flags);
    return rc;
}

static int64_t enum_device(uint32_t index, struct display_enum_device *result)
{
    irq_state flags = lock_display();
    uint32_t total = 0, selected = UINT32_MAX;
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) {
        if (!devices[i].used) { continue; }
        if (total == index) { selected = i; }
        ++total;
    }
    result->total = total; result->handle = 0;
    if (selected != UINT32_MAX) {
        struct display_device *device = &devices[selected];
        result->handle = device_handle(selected);
        result->state = DISPLAY_STATE_READY;
        result->backend_type = device->backend_type;
        result->stable_id = device->stable_id;
        result->output_count = device->output_count;
        result->capabilities = device->capabilities;
    }
    unlock_display(flags);
    return 0;
}

static int64_t enum_output(uint64_t device_handle_value, uint16_t version, uint32_t index,
                           struct display_enum_output *result)
{
    irq_state flags = lock_display();
    uint32_t device_index, total = 0, selected = UINT32_MAX;
    int rc = get_device_locked(device_handle_value, &device_index);
    if (!rc) {
        for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
            if (!outputs[i].used || outputs[i].device_slot != device_index) { continue; }
            if (total == index) { selected = i; }
            ++total;
        }
        result->total = total; result->handle = 0;
        if (selected != UINT32_MAX) {
            struct display_output *output = &outputs[selected];
            result->handle = output_handle(selected);
            result->state = output->connected ? DISPLAY_STATE_READY : DISPLAY_STATE_DISCONNECTED;
            if (output->uncertain) { result->state = DISPLAY_STATE_UNCERTAIN; }
            result->mode_generation = output->mode_generation;
            result->capabilities = output->capabilities;
            uint32_t mode_index;
            result->mode_handle = 0;
            result->width = result->height = result->stride = result->format = 0;
            result->refresh_num = result->refresh_den = 0;
            if (visible_mode_at(output, version, 0, &mode_index)) {
                const struct display_mode_spec *mode = &output->modes[mode_index].spec;
                result->mode_handle = mode_handle(selected, mode_index);
                result->width = mode->width; result->height = mode->height;
                result->stride = mode->stride; result->format = mode->format;
                result->refresh_num = mode->refresh_num; result->refresh_den = mode->refresh_den;
            }
        }
    }
    unlock_display(flags);
    return rc;
}

static int64_t enum_mode(uint64_t output_handle_value, uint16_t version, uint32_t index,
                         struct display_enum_mode *result)
{
    irq_state flags = lock_display();
    uint32_t output_index;
    int rc = get_output_locked(output_handle_value, &output_index);
    if (!rc) {
        struct display_output *output = &outputs[output_index];
        result->total = visible_mode_count(output, version); result->output_handle = output_handle_value;
        result->handle = 0; result->mode_generation = output->mode_generation;
        uint32_t mode_index;
        if (visible_mode_at(output, version, index, &mode_index)) {
            const struct display_mode_spec *mode = &output->modes[mode_index].spec;
            result->handle = mode_handle(output_index, mode_index);
            result->width = mode->width; result->height = mode->height;
            result->stride = mode->stride; result->format = mode->format;
            result->refresh_num = mode->refresh_num; result->refresh_den = mode->refresh_den;
        }
    }
    unlock_display(flags);
    return rc;
}

static int64_t object_capabilities_locked(uint64_t object, uint16_t version, uint64_t *caps)
{
    uint8_t type = handle_type(object);
    int rc = 0;
    if (type == DISPLAY_HANDLE_DEVICE) {
        uint32_t index; rc = get_device_locked(object, &index);
        if (!rc) { *caps = devices[index].capabilities; }
    } else if (type == DISPLAY_HANDLE_OUTPUT) {
        uint32_t index; rc = get_output_locked(object, &index);
        if (!rc) { *caps = outputs[index].capabilities; }
    } else if (type == DISPLAY_HANDLE_SESSION) {
        uint32_t index; rc = get_session_locked(object, &index);
        if (!rc && sessions[index].abi_version != version) { rc = -DISPLAY_ERR_NOTSUP; }
        if (!rc) { *caps = outputs[sessions[index].output_slot].capabilities; }
    } else {
        rc = -SEYRIX_ERR_INVAL;
    }
    return rc;
}

static int64_t query_caps(uint64_t object, uint16_t version,
                          struct display_query_caps *result)
{
    irq_state flags = lock_display();
    uint64_t caps = 0;
    int rc = object_capabilities_locked(object, version, &caps);
    if (!rc) {
        result->object_handle = object; result->capabilities = caps;
        result->max_width = DISPLAY_MAX_WIDTH; result->max_height = DISPLAY_MAX_HEIGHT;
        result->max_stride = (uint32_t)DISPLAY_MAX_BUFFER_BYTES;
        result->max_buffers = DISPLAY_MAX_BUFFERS_PER_SESSION;
        result->max_pending = DISPLAY_MAX_PENDING;
        result->event_queue_depth = DISPLAY_EVENT_QUEUE_DEPTH;
        result->max_buffer_bytes = DISPLAY_MAX_BUFFER_BYTES;
    }
    unlock_display(flags);
    return rc;
}

static int64_t query_caps_v2(uint64_t object, struct display_query_caps_v2 *result)
{
    irq_state flags = lock_display();
    uint64_t caps = 0;
    int rc = object_capabilities_locked(object, DISPLAY_ABI_VERSION_2, &caps);
    if (!rc) {
        result->object_handle = object; result->capabilities = caps;
        result->max_width = DISPLAY_V2_MAX_WIDTH;
        result->max_height = DISPLAY_V2_MAX_HEIGHT;
        result->max_stride = DISPLAY_V2_MAX_STRIDE;
        result->max_buffers = DISPLAY_MAX_BUFFERS_PER_SESSION;
        result->max_pending = DISPLAY_MAX_PENDING;
        result->event_queue_depth = DISPLAY_EVENT_QUEUE_DEPTH;
        result->max_modes = DISPLAY_MAX_MODES;
        result->max_sessions = DISPLAY_MAX_SESSIONS;
        result->max_total_buffers = DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION;
        result->page_size = (uint32_t)PAGE_SIZE;
        result->max_buffer_bytes = DISPLAY_V2_MAX_BUFFER_BYTES;
        result->max_session_bytes = DISPLAY_V2_MAX_SESSION_BYTES;
        result->max_global_bytes = DISPLAY_V2_GLOBAL_BYTES;
        result->max_combined_display_bytes = DISPLAY_TOTAL_GLOBAL_BYTES;
        result->free_reserve_bytes = DISPLAY_FREE_RESERVE_BYTES;
    }
    unlock_display(flags);
    return rc;
}

static int64_t session_enter(uint64_t handle, uint64_t pid, uint16_t version,
                             uint32_t *index)
{
    irq_state flags = lock_display();
    int rc = get_session_locked(handle, index);
    if (!rc) {
        struct display_session *session = &sessions[*index];
        if (session->owner_pid != pid) { rc = -SEYRIX_ERR_ACCESS; }
        else if (session->abi_version != version) { rc = -DISPLAY_ERR_NOTSUP; }
        else if (session->closing) { rc = -DISPLAY_ERR_CANCELED; }
        else if (session->operations == UINT32_MAX) { rc = -SEYRIX_ERR_OVERFLOW; }
        else { ++session->operations; }
    }
    unlock_display(flags);
    return rc;
}

static void session_leave(uint32_t index)
{
    irq_state flags = lock_display();
    if (sessions[index].used && sessions[index].operations) { --sessions[index].operations; }
    unlock_display(flags);
}

static int64_t acquire_session(uint64_t output_handle_value, uint64_t pid, uint16_t version,
                               struct display_session_acquire *request)
{
    uint32_t output_index, mode_index, device_index, session_index;
    struct display_backend_ops const *ops;
    void *context;
    struct display_mode_spec mode;
    uint64_t output_generation, mode_generation;
    irq_state flags = lock_display();
    int rc = get_output_locked(output_handle_value, &output_index);
    if (!rc) {
        struct display_output *output = &outputs[output_index];
        if (!output->connected) { rc = -DISPLAY_ERR_DISCONNECTED; }
        else if (output->uncertain) { rc = -DISPLAY_ERR_UNCERTAIN; }
        else if (output->session_slot != DISPLAY_SESSION_NONE) { rc = -SEYRIX_ERR_BUSY; }
        else if (request->mode_generation != output->mode_generation) { rc = -DISPLAY_ERR_STALE; }
        else {
            rc = get_mode_locked(request->mode_handle, output_index, &mode_index);
            if (!rc && !valid_mode_for_version(&output->modes[mode_index].spec, version)) {
                rc = -DISPLAY_ERR_NOTSUP;
            }
            if (!rc) {
                device_index = output->device_slot;
                ops = devices[device_index].ops; context = devices[device_index].context;
                mode = output->modes[mode_index].spec;
                output_generation = output->generation;
                mode_generation = output->mode_generation;
            }
        }
    }
    unlock_display(flags);
    if (rc) { return rc; }
    rc = (int)ops->validate_mode(context, output_handle_value, request->mode_handle, &mode);
    if (rc) { return rc; }

    flags = lock_display();
    if (!outputs[output_index].used || outputs[output_index].generation != output_generation ||
        !outputs[output_index].connected || outputs[output_index].mode_generation != mode_generation ||
        outputs[output_index].session_slot != DISPLAY_SESSION_NONE) {
        rc = -DISPLAY_ERR_STALE;
    } else {
        rc = allocate_session_locked(&session_index);
        if (!rc) {
            struct display_session *session = &sessions[session_index];
            uint32_t generation = session->generation;
            bool retired = session->retired;
            memset(session, 0, sizeof(*session));
            session->generation = generation; session->retired = retired;
            session->used = true; session->owner_pid = pid;
            session->abi_version = version;
            session->output_slot = output_index; session->mode_generation = mode_generation;
            outputs[output_index].session_slot = session_index;
            request->session_handle = session_handle(session_index);
            request->mode_generation = mode_generation;
        }
    }
    unlock_display(flags);
    return rc;
}

static int64_t allocate_buffer(uint32_t session_index, uint16_t version,
                               struct display_buffer_create *request,
                               uint64_t *created_handle)
{
    uint32_t output_index, device_index, slot;
    uint64_t output_handle_value, byte_size, allocation_size;
    struct display_backend_ops const *ops;
    void *context;
    struct display_mode_spec mode;
    uint32_t max_width = version == DISPLAY_ABI_VERSION_2 ? DISPLAY_V2_MAX_WIDTH : DISPLAY_MAX_WIDTH;
    uint32_t max_height = version == DISPLAY_ABI_VERSION_2 ? DISPLAY_V2_MAX_HEIGHT : DISPLAY_MAX_HEIGHT;
    uint32_t max_stride = version == DISPLAY_ABI_VERSION_2 ? DISPLAY_V2_MAX_STRIDE : UINT32_MAX;
    uint64_t max_buffer_bytes = version == DISPLAY_ABI_VERSION_2 ?
                               DISPLAY_V2_MAX_BUFFER_BYTES : DISPLAY_MAX_BUFFER_BYTES;
    if (!request->width || request->width > max_width ||
        !request->height || request->height > max_height ||
        request->stride > max_stride ||
        request->width > UINT32_MAX / 4u ||
        request->format != DISPLAY_FORMAT_XRGB8888 ||
        request->stride < request->width * 4u || (request->stride & 3u)) {
        return -SEYRIX_ERR_INVAL;
    }
    if ((uint64_t)request->stride > UINT64_MAX / request->height) { return -SEYRIX_ERR_OVERFLOW; }
    byte_size = (uint64_t)request->stride * request->height;
    /* Versioned dimension limits do not override the payload byte cap. */
    if (byte_size > max_buffer_bytes) { return -SEYRIX_ERR_NOMEM; }
    allocation_size = allocation_pages(byte_size) * PAGE_SIZE;

    irq_state flags = lock_display();
    struct display_session *session = &sessions[session_index];
    output_index = session->output_slot;
    struct display_output *output = &outputs[output_index];
    if (session->uncertain || output->uncertain) {
        unlock_display(flags); return -DISPLAY_ERR_UNCERTAIN;
    }
    if (!output->connected) { unlock_display(flags); return -DISPLAY_ERR_DISCONNECTED; }
    if (output->mode_generation != session->mode_generation) { unlock_display(flags); return -DISPLAY_ERR_STALE; }
    uint32_t mode_index = 0;
    for (; mode_index < output->mode_count; ++mode_index) {
        const struct display_mode_spec *candidate = &output->modes[mode_index].spec;
        if (candidate->width == request->width && candidate->height == request->height &&
            candidate->format == request->format) { mode = *candidate; break; }
    }
    if (mode_index == output->mode_count) { unlock_display(flags); return -DISPLAY_ERR_NOTSUP; }
    if (request->stride < mode.stride) { unlock_display(flags); return -DISPLAY_ERR_NOTSUP; }
    uint64_t abi_memory_used = version == DISPLAY_ABI_VERSION_2 ? memory_used_v2 : memory_used_v1;
    uint64_t max_session_bytes = session_quota(version);
    uint64_t max_global_bytes = global_quota(version);
    uint64_t max_output_bytes = version == DISPLAY_ABI_VERSION_2 ?
                                DISPLAY_V2_MAX_OUTPUT_BYTES : DISPLAY_V1_MAX_OUTPUT_BYTES;
    if (session->abi_version != version || session->bytes_used > max_session_bytes ||
        output->bytes_used > max_output_bytes ||
        abi_memory_used > max_global_bytes || memory_used > DISPLAY_TOTAL_GLOBAL_BYTES ||
        allocation_size > max_session_bytes - session->bytes_used ||
        allocation_size > max_output_bytes - output->bytes_used ||
        allocation_size > max_global_bytes - abi_memory_used ||
        allocation_size > DISPLAY_TOTAL_GLOBAL_BYTES - memory_used) {
        unlock_display(flags); return -SEYRIX_ERR_NOMEM;
    }
    uint64_t page_count = allocation_pages(allocation_size);
    uint64_t reserve_pages = DISPLAY_FREE_RESERVE_BYTES / PAGE_SIZE;
    if (page_count > UINT64_MAX - reserve_pages ||
        pmm_free_count() < page_count + reserve_pages) {
        unlock_display(flags); return -SEYRIX_ERR_NOMEM;
    }
    int rc = allocate_buffer_locked(session_index, &slot);
    if (rc) { unlock_display(flags); return rc; }
    struct display_buffer *buffer = &buffers[slot];
    uint32_t generation = buffer->generation;
    bool retired = buffer->retired;
    memset(buffer, 0, sizeof(*buffer));
    buffer->generation = generation; buffer->retired = retired;
    buffer->used = true; buffer->session_slot = session_index;
    buffer->width = request->width; buffer->height = request->height;
    buffer->stride = request->stride; buffer->format = request->format;
    buffer->byte_size = byte_size; buffer->allocation_size = allocation_size;
    buffer->state = DISPLAY_BUFFER_WRITING;
    session->bytes_used += allocation_size; output->bytes_used += allocation_size;
    memory_used += allocation_size;
    if (version == DISPLAY_ABI_VERSION_2) { memory_used_v2 += allocation_size; }
    else { memory_used_v1 += allocation_size; }
    output_handle_value = output_handle(output_index);
    *created_handle = buffer_handle(slot);
    device_index = output->device_slot;
    ops = devices[device_index].ops; context = devices[device_index].context;
    unlock_display(flags);

    rc = (int)ops->prepare_buffer(context, output_handle_value, request->width,
                                  request->height, request->stride, request->format, byte_size);
    if (rc) { goto rollback; }
    page_count = allocation_pages(allocation_size);
    for (uint32_t i = 0; i < page_count; ++i) {
        uint64_t physical = pmm_alloc_page_preserving(reserve_pages);
        if (!physical) {
            rc = -SEYRIX_ERR_NOMEM; goto rollback;
        }
        buffers[slot].pages[i] = physical;
        buffers[slot].page_count = i + 1;
        memset((void *)(uintptr_t)(boot_info.hhdm + physical), 0, (size_t)PAGE_SIZE);
    }

    flags = lock_display();
    if (!sessions[session_index].used || sessions[session_index].closing ||
        !buffers[slot].used || buffers[slot].generation != handle_generation(*created_handle)) {
        unlock_display(flags); rc = -DISPLAY_ERR_CANCELED; goto rollback;
    }
    buffers[slot].state = DISPLAY_BUFFER_FREE;
    request->buffer_handle = *created_handle; request->byte_size = byte_size;
    unlock_display(flags);
    return 0;

rollback:
    free_buffer_pages(slot);
    flags = lock_display();
    if (buffers[slot].used && buffers[slot].generation == handle_generation(*created_handle)) {
        struct display_session *owner = &sessions[session_index];
        if (owner->bytes_used >= allocation_size) { owner->bytes_used -= allocation_size; }
        if (outputs[output_index].bytes_used >= allocation_size) {
            outputs[output_index].bytes_used -= allocation_size;
        }
        if (memory_used >= allocation_size) { memory_used -= allocation_size; }
        if (version == DISPLAY_ABI_VERSION_2) {
            if (memory_used_v2 >= allocation_size) { memory_used_v2 -= allocation_size; }
        } else if (memory_used_v1 >= allocation_size) { memory_used_v1 -= allocation_size; }
        retire_buffer_locked(slot);
    }
    unlock_display(flags);
    return rc;
}

static int64_t copy_buffer(uint32_t session_index, struct display_buffer_copy *request)
{
    uint32_t slot;
    irq_state flags = lock_display();
    int rc = get_buffer_locked(request->buffer_handle, &slot);
    if (!rc && (sessions[session_index].uncertain ||
                outputs[sessions[session_index].output_slot].uncertain)) {
        rc = -DISPLAY_ERR_UNCERTAIN;
    }
    if (!rc && buffers[slot].session_slot != session_index) { rc = -SEYRIX_ERR_ACCESS; }
    if (!rc && (buffers[slot].state != DISPLAY_BUFFER_FREE &&
                buffers[slot].state != DISPLAY_BUFFER_READY)) { rc = -SEYRIX_ERR_BUSY; }
    if (!rc && request->byte_size != buffers[slot].byte_size) { rc = -SEYRIX_ERR_INVAL; }
    if (!rc && (!request->source_address ||
                request->source_address > UINT64_MAX - request->byte_size)) { rc = -SEYRIX_ERR_FAULT; }
    if (!rc) { buffers[slot].state = DISPLAY_BUFFER_WRITING; }
    unlock_display(flags);
    if (rc) { return rc; }

    uint64_t offset = 0;
    while (offset < request->byte_size) {
        uint64_t source = request->source_address + offset;
        uint64_t dest_page_index = offset / PAGE_SIZE;
        uint64_t dest_page_offset = offset % PAGE_SIZE;
        uint64_t source_left = PAGE_SIZE - (source & (PAGE_SIZE - 1));
        uint64_t dest_left = PAGE_SIZE - dest_page_offset;
        uint64_t amount = request->byte_size - offset;
        if (amount > source_left) { amount = source_left; }
        if (amount > dest_left) { amount = dest_left; }
        uint64_t physical = buffers[slot].pages[dest_page_index];
        void *destination = (void *)(uintptr_t)(boot_info.hhdm + physical + dest_page_offset);
        if (!usercopy_from(destination, source, (size_t)amount)) {
            rc = -SEYRIX_ERR_FAULT; break;
        }
        offset += amount;
    }
    flags = lock_display();
    if (buffers[slot].used) {
        buffers[slot].state = rc ? DISPLAY_BUFFER_FREE : DISPLAY_BUFFER_READY;
    }
    unlock_display(flags);
    return rc;
}

static int64_t destroy_buffer(uint32_t session_index, uint64_t handle)
{
    uint32_t slot, output_index = UINT32_MAX;
    uint16_t version = 0;
    irq_state flags = lock_display();
    int rc = get_buffer_locked(handle, &slot);
    if (!rc && buffers[slot].session_slot != session_index) { rc = -SEYRIX_ERR_ACCESS; }
    if (!rc && (buffers[slot].state != DISPLAY_BUFFER_FREE &&
                buffers[slot].state != DISPLAY_BUFFER_READY)) { rc = -SEYRIX_ERR_BUSY; }
    uint64_t allocation_size = 0;
    if (!rc) {
        buffers[slot].state = DISPLAY_BUFFER_WRITING;
        allocation_size = buffers[slot].allocation_size;
        version = sessions[session_index].abi_version;
        output_index = sessions[session_index].output_slot;
    }
    unlock_display(flags);
    if (rc) { return rc; }
    free_buffer_pages(slot);
    flags = lock_display();
    struct display_session *session = &sessions[session_index];
    if (session->bytes_used >= allocation_size) { session->bytes_used -= allocation_size; }
    if (output_index < DISPLAY_MAX_OUTPUTS && outputs[output_index].bytes_used >= allocation_size) {
        outputs[output_index].bytes_used -= allocation_size;
    }
    if (memory_used >= allocation_size) { memory_used -= allocation_size; }
    if (version == DISPLAY_ABI_VERSION_2) {
        if (memory_used_v2 >= allocation_size) { memory_used_v2 -= allocation_size; }
    } else if (memory_used_v1 >= allocation_size) { memory_used_v1 -= allocation_size; }
    retire_buffer_locked(slot);
    unlock_display(flags);
    return 0;
}

static int64_t present_buffer(uint32_t session_index, struct display_present *request)
{
    uint32_t buffer_index, output_index, device_index;
    uint64_t session_handle_value, output_handle_value, sequence;
    struct display_backend_ops const *ops;
    void *context;
    irq_state flags = lock_display();
    int rc = get_buffer_locked(request->buffer_handle, &buffer_index);
    if (!rc && buffers[buffer_index].session_slot != session_index) { rc = -SEYRIX_ERR_ACCESS; }
    struct display_session *session = &sessions[session_index];
    output_index = session->output_slot;
    struct display_output *output = &outputs[output_index];
    if (!rc && request->flags) { rc = -SEYRIX_ERR_INVAL; }
    if (!rc && request->sync_policy != DISPLAY_SYNC_IMMEDIATE) { rc = -DISPLAY_ERR_NOTSUP; }
    if (!rc && !output->connected) { rc = -DISPLAY_ERR_DISCONNECTED; }
    if (!rc && (output->uncertain || session->uncertain)) { rc = -DISPLAY_ERR_UNCERTAIN; }
    if (!rc && (request->mode_generation != session->mode_generation ||
                request->mode_generation != output->mode_generation)) { rc = -DISPLAY_ERR_STALE; }
    if (!rc && buffers[buffer_index].state != DISPLAY_BUFFER_READY) { rc = -SEYRIX_ERR_BUSY; }
    if (!rc && (output->pending || pending_submissions >= DISPLAY_MAX_PENDING)) { rc = -SEYRIX_ERR_BUSY; }
    if (!rc && next_submission_sequence == UINT64_MAX) { rc = -SEYRIX_ERR_OVERFLOW; }
    if (!rc) {
        sequence = next_submission_sequence++;
        buffers[buffer_index].state = DISPLAY_BUFFER_QUEUED;
        buffers[buffer_index].sequence = sequence;
        ++output->pending; ++pending_submissions;
        device_index = output->device_slot;
        ops = devices[device_index].ops; context = devices[device_index].context;
        session_handle_value = session_handle(session_index);
        output_handle_value = output_handle(output_index);
    }
    unlock_display(flags);
    if (rc) { return rc; }

    struct display_submit_request submit = {
        .session_handle = session_handle_value,
        .output_handle = output_handle_value,
        .buffer_handle = request->buffer_handle,
        .mode_generation = request->mode_generation,
        .sequence = sequence,
        .sync_policy = request->sync_policy,
        .width = buffers[buffer_index].width,
        .height = buffers[buffer_index].height,
        .stride = buffers[buffer_index].stride,
        .format = buffers[buffer_index].format,
        .byte_size = buffers[buffer_index].byte_size,
        .page_count = buffers[buffer_index].page_count,
        .page_physical = buffers[buffer_index].pages
    };
    rc = (int)ops->submit(context, &submit);
    if (rc) {
        flags = lock_display();
        if (buffers[buffer_index].used && buffers[buffer_index].state == DISPLAY_BUFFER_QUEUED &&
            buffers[buffer_index].sequence == sequence) {
            buffers[buffer_index].state = DISPLAY_BUFFER_READY;
            if (outputs[output_index].pending) { --outputs[output_index].pending; }
            if (pending_submissions) { --pending_submissions; }
            struct display_event event;
            event_fill(&event, DISPLAY_EVENT_ERROR, rc, output_handle_value,
                       request->mode_generation, request->buffer_handle, sequence, 0);
            session_push_event_locked(session_index, &event);
        }
        unlock_display(flags);
        return rc;
    }
    request->sequence = sequence;
    return 0;
}

#ifdef SEYRIX_VIRTIO_GPU_TEST
static void virtio_gpu_test_fill(uint32_t slot, uint32_t first, uint32_t second)
{
    const struct display_buffer *buffer = &buffers[slot];
    for (uint32_t y = 0; y < buffer->height; ++y) {
        for (uint32_t x = 0; x < buffer->width; ++x) {
            uint64_t offset = (uint64_t)y * buffer->stride + (uint64_t)x * 4u;
            uint64_t page = offset / PAGE_SIZE;
            uint64_t in_page = offset % PAGE_SIZE;
            uint32_t color = (((x / 32u) ^ (y / 32u)) & 1u) ? first : second;
            *(uint32_t *)(uintptr_t)(boot_info.hhdm + buffer->pages[page] + in_page) = color;
        }
    }
}

static void virtio_gpu_test_wait_ns(uint64_t duration_ns)
{
    uint64_t period = timer_period_ns();
    if (!period) { return; }
    uint64_t ticks = duration_ns / period + (duration_ns % period != 0);
    if (!ticks) { ticks = 1; }
    uint64_t now = kernel_ticks();
    if (ticks > UINT64_MAX - now) { return; }
    uint64_t until = now + ticks;
    while (kernel_ticks() < until) { thread_yield(); }
}

int64_t display_virtio_gpu_test_run(uint64_t output_handle_value)
{
    const uint64_t test_pid = UINT64_C(0x9f470002);
    uint64_t mode_generation, mode_object, session_object = 0, first_handle = 0, second_handle = 0;
    uint32_t output_index, session_index, first_index, second_index;
    int rc;
    irq_state flags = lock_display();
    rc = get_output_locked(output_handle_value, &output_index);
    if (!rc) {
        mode_generation = outputs[output_index].mode_generation;
        mode_object = mode_handle(output_index, 0);
    }
    unlock_display(flags);
    if (rc) { return rc; }

    struct display_session_acquire acquire = {
        .mode_handle = mode_object,
        .mode_generation = mode_generation
    };
    rc = (int)acquire_session(output_handle_value, test_pid, DISPLAY_ABI_VERSION, &acquire);
    if (rc) { return rc; }
    session_object = acquire.session_handle;
    session_index = handle_slot(session_object);

    struct display_buffer_create create = {
        .width = 640, .height = 480, .stride = 640u * 4u,
        .format = DISPLAY_FORMAT_XRGB8888
    };
    rc = (int)allocate_buffer(session_index, DISPLAY_ABI_VERSION, &create, &first_handle);
    if (rc) { goto fail; }
    flags = lock_display();
    rc = get_buffer_locked(first_handle, &first_index);
    if (!rc && buffers[first_index].state == DISPLAY_BUFFER_FREE) {
        buffers[first_index].state = DISPLAY_BUFFER_WRITING;
    } else if (!rc) { rc = -DISPLAY_ERR_UNCERTAIN; }
    unlock_display(flags);
    if (rc) { goto fail; }
    virtio_gpu_test_fill(first_index, UINT32_C(0x00ff0000), UINT32_C(0x000000ff));
    flags = lock_display();
    if (!buffers[first_index].used || buffers[first_index].state != DISPLAY_BUFFER_WRITING) {
        rc = -DISPLAY_ERR_UNCERTAIN;
    } else { buffers[first_index].state = DISPLAY_BUFFER_READY; }
    unlock_display(flags);
    if (rc) { goto fail; }

    struct display_present present = {
        .buffer_handle = first_handle,
        .mode_generation = mode_generation,
        .sync_policy = DISPLAY_SYNC_IMMEDIATE
    };
    rc = (int)present_buffer(session_index, &present);
    if (rc) { goto fail; }
    flags = lock_display();
    rc = get_buffer_locked(first_handle, &first_index);
    if (!rc && buffers[first_index].state != DISPLAY_BUFFER_ACTIVE) { rc = -DISPLAY_ERR_UNCERTAIN; }
    unlock_display(flags);
    if (rc) { goto fail; }
    log_text("VIRTIO_GPU_SCREENSHOT_A\n");
    virtio_gpu_test_wait_ns(UINT64_C(1200000000));

    create.buffer_handle = 0; create.byte_size = 0;
    rc = (int)allocate_buffer(session_index, DISPLAY_ABI_VERSION, &create, &second_handle);
    if (rc) { goto fail; }
    flags = lock_display();
    rc = get_buffer_locked(second_handle, &second_index);
    if (!rc && buffers[second_index].state == DISPLAY_BUFFER_FREE) {
        buffers[second_index].state = DISPLAY_BUFFER_WRITING;
    } else if (!rc) { rc = -DISPLAY_ERR_UNCERTAIN; }
    unlock_display(flags);
    if (rc) { goto fail; }
    virtio_gpu_test_fill(second_index, UINT32_C(0x0000ff00), UINT32_C(0x00ffff00));
    flags = lock_display();
    if (!buffers[second_index].used || buffers[second_index].state != DISPLAY_BUFFER_WRITING) {
        rc = -DISPLAY_ERR_UNCERTAIN;
    } else { buffers[second_index].state = DISPLAY_BUFFER_READY; }
    unlock_display(flags);
    if (rc) { goto fail; }

    present = (struct display_present){
        .buffer_handle = second_handle,
        .mode_generation = mode_generation,
        .sync_policy = DISPLAY_SYNC_IMMEDIATE
    };
    rc = (int)present_buffer(session_index, &present);
    if (rc) { goto fail; }
    flags = lock_display();
    rc = get_buffer_locked(first_handle, &first_index);
    if (!rc) { rc = get_buffer_locked(second_handle, &second_index); }
    if (!rc && (buffers[first_index].state != DISPLAY_BUFFER_FREE ||
                buffers[second_index].state != DISPLAY_BUFFER_ACTIVE)) {
        rc = -DISPLAY_ERR_UNCERTAIN;
    }
    unlock_display(flags);
    if (rc) { goto fail; }
    log_text("VIRTIO_GPU_SCREENSHOT_B\n");
    virtio_gpu_test_wait_ns(UINT64_C(3000000000));

    rc = (int)destroy_buffer(session_index, first_handle);
    if (rc) { goto fail; }
    first_handle = 0;
    rc = (int)release_session(session_object, test_pid, DISPLAY_ABI_VERSION);
    if (rc) { goto fail; }
    log_text("PASS: VirtIO-GPU two-buffer replacement, safe backing release, resource teardown, and reset\n");
    return 0;

fail:
    if (session_object) { (void)release_session(session_object, test_pid, DISPLAY_ABI_VERSION); }
    return rc ? rc : -DISPLAY_ERR_UNCERTAIN;
}
#endif

static int64_t query_buffer(uint32_t session_index, struct display_buffer_query *result)
{
    irq_state flags = lock_display();
    uint32_t slot;
    int rc = get_buffer_locked(result->buffer_handle, &slot);
    if (!rc && buffers[slot].session_slot != session_index) { rc = -SEYRIX_ERR_ACCESS; }
    if (!rc) {
        struct display_buffer *buffer = &buffers[slot];
        result->width = buffer->width; result->height = buffer->height;
        result->stride = buffer->stride; result->format = buffer->format;
        result->byte_size = buffer->byte_size; result->state = buffer->state;
        result->sequence = buffer->sequence;
    }
    unlock_display(flags);
    return rc;
}

static int64_t take_event(uint32_t session_index, uint64_t session_handle_value,
                          uint16_t version,
                          uint64_t address, uint32_t size, union display_request *request,
                          bool wait)
{
    struct display_event event;
    uint64_t deadline = 0, timeout = ((struct display_event *)request->bytes)->timeout_ns;
    uint64_t waiter_id = thread_current_id();
    if (wait && timeout) {
        uint64_t period = timer_period_ns();
        if (!period) { return -DISPLAY_ERR_TIMEOUT; }
        uint64_t ticks = timeout / period + (timeout % period != 0);
        uint64_t now = kernel_ticks();
        if (ticks > UINT64_MAX - now) { return -SEYRIX_ERR_OVERFLOW; }
        deadline = now + ticks;
    }
    for (;;) {
        uint64_t observed_sequence = 0;
        bool have_event = false, synthetic = false;
        irq_state flags = lock_display();
        struct display_session *session = &sessions[session_index];
        if (!session->used || session->closing) {
            unlock_display(flags); return -DISPLAY_ERR_CANCELED;
        }
        if (session->event_reserved) {
            unlock_display(flags); return -SEYRIX_ERR_BUSY;
        }
        if (session->event_count) {
            event = session->events[session->event_head].event;
            observed_sequence = event.event_sequence;
            session->event_reserved = true; session->reserved_sequence = observed_sequence;
            have_event = true;
        } else if (session->lost_events && !session->overflow_reported) {
            event_fill(&event, DISPLAY_EVENT_OVERFLOW, -DISPLAY_ERR_UNCERTAIN,
                       output_handle(session->output_slot), session->mode_generation,
                       0, 0, session->lost_events);
            event.event_sequence = session->event_sequence;
            observed_sequence = event.event_sequence;
            session->event_reserved = true; session->reserved_sequence = observed_sequence;
            have_event = true; synthetic = true;
        } else if (!wait) {
            unlock_display(flags); return 0;
        } else if (timeout && kernel_ticks() >= deadline) {
            if (session->waiter == waiter_id) { session->waiter = 0; }
            unlock_display(flags); return -DISPLAY_ERR_TIMEOUT;
        } else if (!waiter_id) {
            unlock_display(flags); return -SEYRIX_ERR_BUSY;
        } else {
            if (session->waiter && session->waiter != waiter_id) {
                unlock_display(flags); return -SEYRIX_ERR_BUSY;
            }
            session->waiter = waiter_id;
            unlock_display(flags);
            if (timeout) {
                arch_irq_enable();
                thread_yield();
                (void)arch_irq_save();
            } else {
                arch_syscall_block();
            }
            flags = lock_display();
            session = &sessions[session_index];
            if (session->waiter == waiter_id) { session->waiter = 0; }
            unlock_display(flags);
            continue;
        }
        unlock_display(flags);
        if (!have_event) { return 0; }

        struct display_event *output = (struct display_event *)request->bytes;
        *output = event;
        output->header.size = size; output->header.version = version;
        if (!request_write(address, size, request)) {
            flags = lock_display();
            session = &sessions[session_index];
            if (session->event_reserved && session->reserved_sequence == observed_sequence) {
                session->event_reserved = false; session->reserved_sequence = 0;
            }
            unlock_display(flags);
            return -SEYRIX_ERR_FAULT;
        }
        flags = lock_display();
        session = &sessions[session_index];
        if (!session->event_reserved || session->reserved_sequence != observed_sequence) {
            unlock_display(flags); return -DISPLAY_ERR_STALE;
        }
        session->event_reserved = false; session->reserved_sequence = 0;
        if (synthetic) {
            session->overflow_reported = true;
        } else if (session->event_count &&
                   session->events[session->event_head].event.event_sequence == observed_sequence) {
            session->event_head = (session->event_head + 1) % DISPLAY_EVENT_QUEUE_DEPTH;
            --session->event_count;
        } else {
            unlock_display(flags); return -DISPLAY_ERR_STALE;
        }
        unlock_display(flags);
        (void)session_handle_value;
        return 1;
    }
}

static int64_t release_session(uint64_t handle, uint64_t pid, uint16_t version)
{
    uint32_t session_index, output_index, device_index;
    struct display_backend_ops const *ops;
    void *context;
    irq_state flags = lock_display();
    int rc = get_session_locked(handle, &session_index);
    if (!rc) {
        struct display_session *session = &sessions[session_index];
        if (session->owner_pid != pid) { rc = -SEYRIX_ERR_ACCESS; }
        else if (session->abi_version != version) { rc = -DISPLAY_ERR_NOTSUP; }
        else if (session->operations || session->waiter || session->event_reserved) { rc = -SEYRIX_ERR_BUSY; }
        else if (session->output_slot >= DISPLAY_MAX_OUTPUTS || !outputs[session->output_slot].used) {
            rc = -DISPLAY_ERR_STALE;
        } else {
            output_index = session->output_slot;
            device_index = outputs[output_index].device_slot;
            ops = devices[device_index].ops; context = devices[device_index].context;
            session->closing = true;
        }
    }
    unlock_display(flags);
    if (rc) { return rc; }
    rc = (int)ops->quiesce_session(context, handle);
    if (rc) {
        flags = lock_display();
        if (sessions[session_index].used) { sessions[session_index].closing = false; }
        unlock_display(flags);
        return rc;
    }
    return release_session_storage(session_index, output_index);
}

static int64_t release_session_storage(uint32_t session_index, uint32_t output_index)
{
    uint32_t slots[DISPLAY_MAX_BUFFERS_PER_SESSION] = {0};
    uint32_t count = 0;
    uint64_t allocated = 0;
    uint16_t version;
    irq_state flags = lock_display();
    if (!sessions[session_index].used || !sessions[session_index].closing) {
        unlock_display(flags); return -DISPLAY_ERR_STALE;
    }
    version = sessions[session_index].abi_version;
    if (sessions[session_index].operations) { unlock_display(flags); return -SEYRIX_ERR_BUSY; }
    for (uint32_t i = session_index * DISPLAY_MAX_BUFFERS_PER_SESSION;
         i < (session_index + 1) * DISPLAY_MAX_BUFFERS_PER_SESSION; ++i) {
        if (!buffers[i].used) { continue; }
        if (buffers[i].state == DISPLAY_BUFFER_WRITING) {
            unlock_display(flags); return -DISPLAY_ERR_UNCERTAIN;
        }
        buffers[i].state = DISPLAY_BUFFER_WRITING;
        slots[count] = i;
        allocated += buffers[i].allocation_size; ++count;
    }
    unlock_display(flags);
    for (uint32_t i = 0; i < count; ++i) { free_buffer_pages(slots[i]); }
    flags = lock_display();
    if (outputs[output_index].pending) {
        if (pending_submissions >= outputs[output_index].pending) {
            pending_submissions -= outputs[output_index].pending;
        } else { pending_submissions = 0; }
        outputs[output_index].pending = 0;
    }
    for (uint32_t i = 0; i < count; ++i) { retire_buffer_locked(slots[i]); }
    if (sessions[session_index].bytes_used >= allocated) { sessions[session_index].bytes_used -= allocated; }
    if (outputs[output_index].bytes_used >= allocated) { outputs[output_index].bytes_used -= allocated; }
    if (memory_used >= allocated) { memory_used -= allocated; }
    if (version == DISPLAY_ABI_VERSION_2) {
        if (memory_used_v2 >= allocated) { memory_used_v2 -= allocated; }
    } else if (memory_used_v1 >= allocated) { memory_used_v1 -= allocated; }
    if (outputs[output_index].used && outputs[output_index].session_slot == session_index) {
        outputs[output_index].active_buffer = 0;
        outputs[output_index].session_slot = DISPLAY_SESSION_NONE;
    }
    struct display_session *session = &sessions[session_index];
    uint32_t generation = next_generation(session->generation, &session->retired);
    bool retired = session->retired;
    memset(session, 0, sizeof(*session));
    session->generation = generation; session->retired = retired;
    unlock_display(flags);
    return 0;
}

static int64_t dispatch_session(uint64_t operation, uint64_t handle, uint64_t address,
                                struct process *process, union display_request *request,
                                uint32_t size, uint16_t version)
{
    uint32_t index;
    int64_t rc = session_enter(handle, process->pid, version, &index);
    if (rc) { return rc; }
    switch (operation) {
    case DISPLAY_BUFFER_CREATE:
        rc = allocate_buffer(index, version, (struct display_buffer_create *)request->bytes,
                             &((struct display_buffer_create *)request->bytes)->buffer_handle);
        break;
    case DISPLAY_BUFFER_COPY:
        rc = copy_buffer(index, (struct display_buffer_copy *)request->bytes);
        break;
    case DISPLAY_BUFFER_DESTROY:
        rc = destroy_buffer(index, ((struct display_buffer_destroy *)request->bytes)->buffer_handle);
        break;
    case DISPLAY_PRESENT:
        rc = present_buffer(index, (struct display_present *)request->bytes);
        break;
    case DISPLAY_BUFFER_QUERY:
        rc = query_buffer(index, (struct display_buffer_query *)request->bytes);
        break;
    case DISPLAY_EVENT_POLL:
    case DISPLAY_EVENT_WAIT:
        rc = take_event(index, handle, version, address, size, request,
                        operation == DISPLAY_EVENT_WAIT);
        break;
    default:
        rc = -SEYRIX_ERR_INVAL;
        break;
    }
    session_leave(index);
    return rc;
}

int64_t display_syscall(struct syscall_frame *frame, struct process *process)
{
    if (!frame || !process_has_capability(process, PROCESS_CAP_DISPLAY)) { return -SEYRIX_ERR_ACCESS; }
    uint64_t operation = frame->rdi, primary = frame->rsi, address = frame->rdx;
    uint32_t expected_v1, expected_v2;
    switch (operation) {
    case DISPLAY_ENUM_DEVICES:
        expected_v1 = expected_v2 = sizeof(struct display_enum_device); break;
    case DISPLAY_ENUM_OUTPUTS:
        expected_v1 = expected_v2 = sizeof(struct display_enum_output); break;
    case DISPLAY_QUERY_OUTPUT:
        expected_v1 = expected_v2 = sizeof(struct display_query_output); break;
    case DISPLAY_ENUM_MODES:
        expected_v1 = expected_v2 = sizeof(struct display_enum_mode); break;
    case DISPLAY_QUERY_CAPS:
        expected_v1 = sizeof(struct display_query_caps);
        expected_v2 = sizeof(struct display_query_caps_v2); break;
    case DISPLAY_SESSION_ACQUIRE:
        expected_v1 = expected_v2 = sizeof(struct display_session_acquire); break;
    case DISPLAY_SESSION_RELEASE:
        expected_v1 = expected_v2 = sizeof(struct display_session_release); break;
    case DISPLAY_BUFFER_CREATE:
        expected_v1 = expected_v2 = sizeof(struct display_buffer_create); break;
    case DISPLAY_BUFFER_COPY:
        expected_v1 = expected_v2 = sizeof(struct display_buffer_copy); break;
    case DISPLAY_BUFFER_DESTROY:
        expected_v1 = expected_v2 = sizeof(struct display_buffer_destroy); break;
    case DISPLAY_PRESENT:
        expected_v1 = expected_v2 = sizeof(struct display_present); break;
    case DISPLAY_BUFFER_QUERY:
        expected_v1 = expected_v2 = sizeof(struct display_buffer_query); break;
    case DISPLAY_EVENT_POLL: case DISPLAY_EVENT_WAIT:
        expected_v1 = expected_v2 = sizeof(struct display_event); break;
    default: return -SEYRIX_ERR_INVAL;
    }
    union display_request request;
    uint32_t size;
    uint16_t abi_version;
    int64_t rc = request_read(address, expected_v1, expected_v2, &request, &size, &abi_version);
    if (rc) { return rc; }
    bool write_back = false;
    switch (operation) {
    case DISPLAY_ENUM_DEVICES:
        rc = enum_device(((struct display_enum_device *)request.bytes)->index,
                         (struct display_enum_device *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_ENUM_OUTPUTS:
        rc = enum_output(primary, abi_version, ((struct display_enum_output *)request.bytes)->index,
                         (struct display_enum_output *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_QUERY_OUTPUT:
        rc = read_output_info(primary, abi_version, (struct display_query_output *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_ENUM_MODES:
        rc = enum_mode(primary, abi_version, ((struct display_enum_mode *)request.bytes)->index,
                       (struct display_enum_mode *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_QUERY_CAPS:
        rc = abi_version == DISPLAY_ABI_VERSION_2 ?
             query_caps_v2(primary, (struct display_query_caps_v2 *)request.bytes) :
             query_caps(primary, abi_version, (struct display_query_caps *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_SESSION_ACQUIRE:
        rc = acquire_session(primary, process->pid, abi_version,
                             (struct display_session_acquire *)request.bytes);
        write_back = !rc; break;
    case DISPLAY_SESSION_RELEASE:
        rc = release_session(primary, process->pid, abi_version);
        break;
    case DISPLAY_BUFFER_CREATE: case DISPLAY_BUFFER_COPY: case DISPLAY_BUFFER_DESTROY:
    case DISPLAY_PRESENT: case DISPLAY_BUFFER_QUERY:
        rc = dispatch_session(operation, primary, address, process, &request, size, abi_version);
        write_back = !rc && operation != DISPLAY_BUFFER_COPY && operation != DISPLAY_BUFFER_DESTROY;
        break;
    case DISPLAY_EVENT_POLL: case DISPLAY_EVENT_WAIT:
        rc = dispatch_session(operation, primary, address, process, &request, size, abi_version);
        break;
    default:
        rc = -SEYRIX_ERR_INVAL;
        break;
    }
    if (write_back) { ((struct display_abi_header *)request.bytes)->version = abi_version; }
    if (write_back && !request_write(address, size, &request)) {
        if (operation == DISPLAY_SESSION_ACQUIRE) {
            struct display_session_acquire *acquire = (struct display_session_acquire *)request.bytes;
            (void)release_session(acquire->session_handle, process->pid, abi_version);
        } else if (operation == DISPLAY_BUFFER_CREATE) {
            struct display_buffer_create *create = (struct display_buffer_create *)request.bytes;
            struct display_buffer_destroy cleanup = {
                { sizeof(cleanup), abi_version, 0 }, create->buffer_handle
            };
            union display_request cleanup_request;
            memset(&cleanup_request, 0, sizeof(cleanup_request));
            *(struct display_buffer_destroy *)cleanup_request.bytes = cleanup;
            (void)dispatch_session(DISPLAY_BUFFER_DESTROY, primary, address, process,
                                   &cleanup_request, sizeof(cleanup), abi_version);
        }
        return -SEYRIX_ERR_FAULT;
    }
    return rc;
}

void display_cleanup(uint64_t pid)
{
    uint64_t wake[DISPLAY_MAX_SESSIONS] = {0};
    irq_state flags = lock_display();
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) {
        if (!sessions[i].used || sessions[i].owner_pid != pid) { continue; }
        sessions[i].closing = true;
        wake[i] = sessions[i].waiter;
    }
    unlock_display(flags);
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) { if (wake[i]) { (void)thread_wake(wake[i]); } }
}

bool display_reap(uint64_t pid)
{
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) {
        uint64_t handle = 0;
        uint32_t output_index = 0, device_index = 0;
        const struct display_backend_ops *ops = 0;
        void *context = 0;
        irq_state flags = lock_display();
        if (sessions[i].used && sessions[i].owner_pid == pid) {
            if (!sessions[i].closing) {
                unlock_display(flags); return false;
            }
            /* Reaping follows exit of every process thread. Clear references
             * left by canceled syscalls before releasing session resources. */
            sessions[i].operations = 0; sessions[i].waiter = 0;
            sessions[i].event_reserved = false;
            output_index = sessions[i].output_slot;
            if (output_index >= DISPLAY_MAX_OUTPUTS || !outputs[output_index].used) {
                unlock_display(flags); return false;
            }
            device_index = outputs[output_index].device_slot;
            ops = devices[device_index].ops; context = devices[device_index].context;
            handle = session_handle(i);
        }
        unlock_display(flags);
        if (!handle) { continue; }
        if (ops->quiesce_session(context, handle)) { return false; }
        if (release_session_storage(i, output_index)) { return false; }
    }
    return true;
}

#ifdef SEYRIX_DISPLAY_TEST
void display_test_registration_counts(uint32_t *device_count, uint32_t *output_count)
{
    if (!device_count || !output_count) { return; }
    uint32_t devices_used = 0, outputs_used = 0;
    irq_state flags = lock_display();
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) { devices_used += devices[i].used; }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) { outputs_used += outputs[i].used; }
    unlock_display(flags);
    *device_count = devices_used;
    *output_count = outputs_used;
}

bool display_test_output_bytes(uint64_t handle, uint64_t *bytes_used)
{
    if (!bytes_used) { return false; }
    irq_state flags = lock_display();
    uint32_t output_index;
    int rc = get_output_locked(handle, &output_index);
    if (!rc) { *bytes_used = outputs[output_index].bytes_used; }
    unlock_display(flags);
    return rc == 0;
}

void display_test_force_next_generation(uint8_t type, uint32_t slot, uint32_t generation)
{
    irq_state flags = lock_display();
    if (type == DISPLAY_HANDLE_DEVICE && slot < DISPLAY_MAX_DEVICES && !devices[slot].used) {
        devices[slot].generation = generation;
    } else if (type == DISPLAY_HANDLE_OUTPUT && slot < DISPLAY_MAX_OUTPUTS && !outputs[slot].used) {
        outputs[slot].generation = generation;
    } else if (type == DISPLAY_HANDLE_SESSION && slot < DISPLAY_MAX_SESSIONS && !sessions[slot].used) {
        sessions[slot].generation = generation;
    } else if (type == DISPLAY_HANDLE_BUFFER &&
               slot < DISPLAY_MAX_SESSIONS * DISPLAY_MAX_BUFFERS_PER_SESSION && !buffers[slot].used) {
        buffers[slot].generation = generation;
    }
    unlock_display(flags);
}

int64_t display_test_unregister_all(void)
{
    irq_state flags = lock_display();
    for (uint32_t i = 0; i < DISPLAY_MAX_SESSIONS; ++i) {
        if (sessions[i].used) { unlock_display(flags); return -SEYRIX_ERR_BUSY; }
    }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        if (!outputs[i].used) { continue; }
        uint32_t device_index = outputs[i].device_slot;
        if (devices[device_index].output_count) { --devices[device_index].output_count; }
        uint32_t generation = next_generation(outputs[i].generation, &outputs[i].retired);
        bool retired = outputs[i].retired;
        memset(&outputs[i], 0, sizeof(outputs[i]));
        outputs[i].generation = generation; outputs[i].mode_generation = 1;
        outputs[i].retired = retired; outputs[i].session_slot = DISPLAY_SESSION_NONE;
    }
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) {
        if (!devices[i].used) { continue; }
        uint32_t generation = next_generation(devices[i].generation, &devices[i].retired);
        bool retired = devices[i].retired;
        memset(&devices[i], 0, sizeof(devices[i]));
        devices[i].generation = generation; devices[i].retired = retired;
    }
    unlock_display(flags);
    return 0;
}

bool display_test_device_used(uint32_t slot)
{ return slot < DISPLAY_MAX_DEVICES && devices[slot].used; }

bool display_test_output_used(uint32_t slot)
{ return slot < DISPLAY_MAX_OUTPUTS && outputs[slot].used; }
#endif
