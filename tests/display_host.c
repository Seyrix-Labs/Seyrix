#include <seyrix/abi.h>
#include <seyrix/boot.h>
#include <seyrix/display.h>
#include <seyrix/display_test.h>
#include <seyrix/memory.h>
#include <seyrix/process.h>
#include <seyrix/pmm.h>
#include <seyrix/scheduler.h>
#include <seyrix/sync.h>
#include <seyrix/syscall.h>
#include <seyrix/time.h>
#include <seyrix/usercopy.h>

#define USER_BASE UINT64_C(0x400000)
#define USER_BYTES (8u * 1024u * 1024u)
#define REQUEST_ADDRESS (USER_BASE + 0x200u)
#define SOURCE_ADDRESS (USER_BASE + 0x10000u)
#define HOST_PMM_PAGES 40000u
#define CHECK(expression) do { if (!(expression)) { return __LINE__; } } while (0)

_Static_assert(PROCESS_CAP_ALL == 31u, "normal administrator capability mask");
_Static_assert((PROCESS_CAP_ALL & PROCESS_CAP_DISPLAY) == 0,
               "normal processes must not receive display access");

struct boot_info boot_info;
static uint8_t host_user[USER_BYTES];
static _Alignas(4096) uint8_t host_pages[HOST_PMM_PAGES * 4096u];
static bool host_page_used[HOST_PMM_PAGES];
static uint64_t host_free_pages = HOST_PMM_PAGES;
static int64_t fail_alloc_after = -1;
static uint64_t fail_copy_from_at, fail_copy_to_at, host_ticks;
static bool irq_enabled = true;
static void (*block_hook)(void);

void *memset(void *destination, int value, size_t length)
{
    uint8_t *out = destination;
    for (size_t i = 0; i < length; ++i) { out[i] = (uint8_t)value; }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t length)
{
    uint8_t *out = destination; const uint8_t *in = source;
    for (size_t i = 0; i < length; ++i) { out[i] = in[i]; }
    return destination;
}

irq_state arch_irq_save(void)
{
    irq_state old = irq_enabled ? UINT64_C(0x200) : 0;
    irq_enabled = false; return old;
}

void arch_irq_restore(irq_state state) { irq_enabled = (state & UINT64_C(0x200)) != 0; }
void arch_irq_enable(void) { irq_enabled = true; }
bool arch_irq_enabled(void) { return irq_enabled; }

void log_text(const char *text) { (void)text; }
void log_hex(const char *text, uint64_t value) { (void)text; (void)value; }
_Noreturn void kernel_panic(const char *reason) { (void)reason; __builtin_trap(); }

uint64_t pmm_alloc_page(void)
{
    if (fail_alloc_after == 0) { fail_alloc_after = -1; return 0; }
    if (fail_alloc_after > 0) { --fail_alloc_after; }
    for (uint32_t i = 0; i < HOST_PMM_PAGES; ++i) {
        if (!host_page_used[i]) {
            host_page_used[i] = true; --host_free_pages;
            return (uint64_t)(i + 1) * PAGE_SIZE;
        }
    }
    return 0;
}

bool pmm_free_page(uint64_t physical)
{
    if (!physical || (physical & (PAGE_SIZE - 1))) { return false; }
    uint64_t index = physical / PAGE_SIZE - 1;
    if (index >= HOST_PMM_PAGES || !host_page_used[index]) { return false; }
    host_page_used[index] = false; ++host_free_pages; return true;
}

uint64_t pmm_alloc_page_preserving(uint64_t minimum_free_pages)
{
    if (host_free_pages <= minimum_free_pages) { return 0; }
    return pmm_alloc_page();
}

uint64_t pmm_free_count(void)
{
    return host_free_pages;
}

static bool user_range(uint64_t address, size_t length)
{
    return address >= USER_BASE && address - USER_BASE <= USER_BYTES &&
           length <= USER_BYTES - (size_t)(address - USER_BASE);
}

bool usercopy_from(void *destination, uint64_t source, size_t length)
{
    if (!user_range(source, length) || (fail_copy_from_at && source >= fail_copy_from_at)) { return false; }
    if (fail_copy_from_at && source + length > fail_copy_from_at) { return false; }
    return memcpy(destination, host_user + (size_t)(source - USER_BASE), length) != 0;
}

bool usercopy_to(uint64_t destination, const void *source, size_t length)
{
    if (!user_range(destination, length) || (fail_copy_to_at && destination >= fail_copy_to_at)) { return false; }
    if (fail_copy_to_at && destination + length > fail_copy_to_at) { return false; }
    (void)memcpy(host_user + (size_t)(destination - USER_BASE), source, length);
    return true;
}

uint64_t thread_current_id(void) { return 1; }
bool thread_wake(uint64_t id) { (void)id; return true; }
bool thread_wake_event(uint64_t id) { (void)id; return true; }
void thread_yield(void) { ++host_ticks; }
void arch_syscall_block(void)
{
    if (block_hook) { void (*hook)(void) = block_hook; block_hook = 0; hook(); }
    else { ++host_ticks; }
}
uint64_t kernel_ticks(void) { return host_ticks; }
uint64_t timer_period_ns(void) { return UINT64_C(10000000); }

static struct process privileged = {.pid = 11, .capabilities = PROCESS_CAP_DISPLAY};
static struct process other = {.pid = 12, .capabilities = PROCESS_CAP_DISPLAY};

static int64_t call(struct process *process, uint64_t operation, uint64_t handle,
                    uint64_t address)
{
    struct syscall_frame frame = {.rdi = operation, .rsi = handle, .rdx = address};
    return display_syscall(&frame, process);
}

static void request_header(struct display_abi_header *header, uint32_t size)
{ *header = (struct display_abi_header){size, DISPLAY_ABI_VERSION, 0}; }

static void request_header_version(struct display_abi_header *header, uint32_t size,
                                   uint16_t version)
{ *header = (struct display_abi_header){size, version, 0}; }

static int64_t open_session_mode_version(uint64_t output, uint16_t version, uint32_t mode_index,
                                         uint64_t *mode_out, uint64_t *generation_out,
                                         uint64_t *session_out)
{
    struct display_enum_mode mode = {0};
    request_header_version(&mode.header, sizeof(mode), version); mode.index = mode_index;
    if (!usercopy_to(REQUEST_ADDRESS, &mode, sizeof(mode))) { return -SEYRIX_ERR_FAULT; }
    int64_t rc = call(&privileged, DISPLAY_ENUM_MODES, output, REQUEST_ADDRESS);
    if (rc) { return rc; }
    if (!usercopy_from(&mode, REQUEST_ADDRESS, sizeof(mode))) { return -SEYRIX_ERR_FAULT; }
    struct display_session_acquire acquire = {0};
    request_header_version(&acquire.header, sizeof(acquire), version);
    acquire.mode_handle = mode.handle; acquire.mode_generation = mode.mode_generation;
    if (!usercopy_to(REQUEST_ADDRESS, &acquire, sizeof(acquire))) { return -SEYRIX_ERR_FAULT; }
    rc = call(&privileged, DISPLAY_SESSION_ACQUIRE, output, REQUEST_ADDRESS);
    if (rc) { return rc; }
    if (!usercopy_from(&acquire, REQUEST_ADDRESS, sizeof(acquire))) { return -SEYRIX_ERR_FAULT; }
    *mode_out = mode.handle; *generation_out = mode.mode_generation;
    *session_out = acquire.session_handle;
    return 0;
}

static int64_t open_session_version(uint64_t output, uint16_t version,
                                   uint64_t *mode_out, uint64_t *generation_out,
                                   uint64_t *session_out)
{ return open_session_mode_version(output, version, 0, mode_out, generation_out, session_out); }

static int64_t open_session(uint64_t output, uint64_t *mode_out, uint64_t *generation_out,
                            uint64_t *session_out)
{ return open_session_version(output, DISPLAY_ABI_VERSION, mode_out, generation_out, session_out); }

static int64_t create_buffer_version(struct process *process, uint64_t session, uint16_t version,
                             uint32_t width,
                             uint32_t height, uint32_t stride, uint64_t *handle,
                             uint64_t *byte_size)
{
    struct display_buffer_create request = {0};
    request_header_version(&request.header, sizeof(request), version);
    request.width = width; request.height = height;
    request.stride = stride; request.format = DISPLAY_FORMAT_XRGB8888;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    int64_t rc = call(process, DISPLAY_BUFFER_CREATE, session, REQUEST_ADDRESS);
    if (rc) { return rc; }
    if (!usercopy_from(&request, REQUEST_ADDRESS, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    *handle = request.buffer_handle; *byte_size = request.byte_size;
    return 0;
}

static int64_t create_buffer(struct process *process, uint64_t session, uint32_t width,
                             uint32_t height, uint32_t stride, uint64_t *handle,
                             uint64_t *byte_size)
{ return create_buffer_version(process, session, DISPLAY_ABI_VERSION, width, height, stride,
                               handle, byte_size); }

static int64_t copy_buffer(struct process *process, uint64_t session, uint64_t buffer,
                           uint64_t source, uint64_t size)
{
    struct display_buffer_copy request = {0};
    request_header(&request.header, sizeof(request));
    request.buffer_handle = buffer; request.source_address = source; request.byte_size = size;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    return call(process, DISPLAY_BUFFER_COPY, session, REQUEST_ADDRESS);
}

static int64_t query_buffer(struct process *process, uint64_t session, uint64_t buffer,
                            struct display_buffer_query *result)
{
    struct display_buffer_query request = {0};
    request_header(&request.header, sizeof(request)); request.buffer_handle = buffer;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    int64_t rc = call(process, DISPLAY_BUFFER_QUERY, session, REQUEST_ADDRESS);
    if (!rc && !usercopy_from(result, REQUEST_ADDRESS, sizeof(*result))) { return -SEYRIX_ERR_FAULT; }
    return rc;
}

static int64_t query_output(struct process *process, uint64_t output,
                            struct display_query_output *result)
{
    struct display_query_output request = {0};
    request_header(&request.header, sizeof(request));
    request.handle = output;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    int64_t rc = call(process, DISPLAY_QUERY_OUTPUT, output, REQUEST_ADDRESS);
    if (!rc && !usercopy_from(result, REQUEST_ADDRESS, sizeof(*result))) {
        return -SEYRIX_ERR_FAULT;
    }
    return rc;
}

static int64_t present_with_sequence(struct process *process, uint64_t session,
                                    uint64_t buffer, uint64_t generation,
                                    uint64_t *sequence)
{
    struct display_present request = {0};
    request_header(&request.header, sizeof(request));
    request.buffer_handle = buffer; request.mode_generation = generation;
    request.sync_policy = DISPLAY_SYNC_IMMEDIATE;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    int64_t rc = call(process, DISPLAY_PRESENT, session, REQUEST_ADDRESS);
    if (!rc && sequence) {
        if (!usercopy_from(&request, REQUEST_ADDRESS, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
        *sequence = request.sequence;
    }
    return rc;
}

static int64_t present(struct process *process, uint64_t session, uint64_t buffer,
                       uint64_t generation)
{ return present_with_sequence(process, session, buffer, generation, 0); }

static int64_t release_session_call(struct process *process, uint64_t session)
{
    struct display_session_release request = {0};
    request_header(&request.header, sizeof(request));
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    return call(process, DISPLAY_SESSION_RELEASE, session, REQUEST_ADDRESS);
}

static int64_t release_session_call_version(struct process *process, uint64_t session,
                                            uint16_t version)
{
    struct display_session_release request = {0};
    request_header_version(&request.header, sizeof(request), version);
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    return call(process, DISPLAY_SESSION_RELEASE, session, REQUEST_ADDRESS);
}

static int64_t destroy_buffer(struct process *process, uint64_t session, uint64_t buffer)
{
    struct display_buffer_destroy request = {0};
    request_header(&request.header, sizeof(request)); request.buffer_handle = buffer;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    return call(process, DISPLAY_BUFFER_DESTROY, session, REQUEST_ADDRESS);
}

static int64_t destroy_buffer_version(struct process *process, uint64_t session,
                                      uint64_t buffer, uint16_t version)
{
    struct display_buffer_destroy request = {0};
    request_header_version(&request.header, sizeof(request), version);
    request.buffer_handle = buffer;
    if (!usercopy_to(REQUEST_ADDRESS, &request, sizeof(request))) { return -SEYRIX_ERR_FAULT; }
    return call(process, DISPLAY_BUFFER_DESTROY, session, REQUEST_ADDRESS);
}

static int64_t get_event(struct process *process, uint64_t session, uint64_t address,
                         bool wait, uint64_t timeout)
{
    struct display_event request = {0};
    request_header(&request.header, sizeof(request)); request.timeout_ns = timeout;
    (void)memcpy(host_user + (REQUEST_ADDRESS - USER_BASE), &request, sizeof(request));
    return call(process, wait ? DISPLAY_EVENT_WAIT : DISPLAY_EVENT_POLL,
                session, address ? address : REQUEST_ADDRESS);
}

static void complete_for_wait(void) { (void)display_mock_complete_next(0, true, true); }

static int64_t registration_validate(void *context, uint64_t output_handle,
                                     uint64_t mode_handle,
                                     const struct display_mode_spec *mode)
{
    (void)context; (void)output_handle; (void)mode_handle;
    return mode && mode->width && mode->height ? 0 : -SEYRIX_ERR_INVAL;
}

static int64_t registration_prepare(void *context, uint64_t output_handle,
                                    uint32_t width, uint32_t height,
                                    uint32_t stride, uint32_t format,
                                    uint64_t byte_size)
{
    (void)context; (void)output_handle; (void)width; (void)height;
    (void)stride; (void)format; (void)byte_size;
    return 0;
}

static int64_t registration_submit(void *context,
                                   const struct display_submit_request *request)
{ (void)context; (void)request; return 0; }

static int64_t registration_quiesce(void *context, uint64_t session_handle)
{ (void)context; (void)session_handle; return 0; }

static int validate_atomic_two_output_registration(void)
{
    const struct display_backend_ops ops = {
        .validate_mode = registration_validate,
        .prepare_buffer = registration_prepare,
        .submit = registration_submit,
        .quiesce_session = registration_quiesce
    };
    const struct display_device_spec device = {
        .stable_id = UINT64_C(0x44554d4d59000001),
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_MOCK,
        .name = "Two-output atomic registration fixture"
    };
    struct display_output_spec pair[2] = {
        {
            .stable_id = UINT64_C(0x44554d4d59000101),
            .capabilities = DISPLAY_CAP_COPY_SUBMIT,
            .mode_count = 1,
            .modes = {{64, 64, 256, DISPLAY_FORMAT_XRGB8888, 0, 0}}
        },
        {
            .stable_id = UINT64_C(0x44554d4d59000102),
            .capabilities = DISPLAY_CAP_COPY_SUBMIT,
            .mode_count = 1,
            .modes = {{64, 64, 256, DISPLAY_FORMAT_XRGB8888, 0, 0}}
        }
    };
    uint32_t device_count = 0, output_count = 0;
    display_test_registration_counts(&device_count, &output_count);
    CHECK(device_count == 1 && output_count == 3);

    struct display_output_spec invalid_pair[2] = {pair[0], pair[1]};
    invalid_pair[1].modes[0].width = 0;
    uint64_t rejected_device = UINT64_C(0xfeedface);
    uint64_t rejected_handles[2] = {UINT64_C(0xfeedface), UINT64_C(0xfeedface)};
    CHECK(display_register_device_outputs(&device, &ops, 0, invalid_pair, 2,
                                          &rejected_device, rejected_handles) ==
          -SEYRIX_ERR_INVAL);
    display_test_registration_counts(&device_count, &output_count);
    CHECK(device_count == 1 && output_count == 3 &&
          rejected_device == UINT64_C(0xfeedface) &&
          rejected_handles[0] == UINT64_C(0xfeedface) &&
          rejected_handles[1] == UINT64_C(0xfeedface));

    uint64_t batch_device = 0, batch_outputs[2] = {0};
    CHECK(display_register_device_outputs(&device, &ops, 0, pair, 2,
                                          &batch_device, batch_outputs) == 0);
    CHECK(batch_device && batch_outputs[0] && batch_outputs[1] &&
          batch_outputs[0] != batch_outputs[1]);
    display_test_registration_counts(&device_count, &output_count);
    CHECK(device_count == 2 && output_count == 5);

    for (uint32_t i = output_count; i < DISPLAY_MAX_OUTPUTS; ++i) {
        struct display_output_spec extra = pair[0];
        extra.stable_id += UINT64_C(0x100) + i;
        uint64_t extra_handle = 0;
        CHECK(display_register_output(batch_device, &extra, &extra_handle) == 0 && extra_handle);
    }
    display_test_registration_counts(&device_count, &output_count);
    CHECK(device_count == 2 && output_count == DISPLAY_MAX_OUTPUTS);

    const struct display_device_spec rejected_device_spec = {
        .stable_id = UINT64_C(0x44554d4d59000002),
        .capabilities = DISPLAY_CAP_COPY_SUBMIT,
        .backend_type = DISPLAY_BACKEND_MOCK,
        .name = "Capacity rejection fixture"
    };
    uint64_t failed_device = UINT64_C(0xfeedface);
    uint64_t failed_outputs[2] = {UINT64_C(0xfeedface), UINT64_C(0xfeedface)};
    CHECK(display_register_device_outputs(&rejected_device_spec, &ops, 0, pair, 2,
                                          &failed_device, failed_outputs) ==
          -SEYRIX_ERR_NOSPC);
    display_test_registration_counts(&device_count, &output_count);
    CHECK(device_count == 2 && output_count == DISPLAY_MAX_OUTPUTS &&
          failed_device == UINT64_C(0xfeedface) &&
          failed_outputs[0] == UINT64_C(0xfeedface) &&
          failed_outputs[1] == UINT64_C(0xfeedface));
    return 0;
}

static int validate_two_output_completion_isolation(uint64_t device_handle,
                                                    uint64_t primary, uint64_t secondary,
                                                    uint64_t baseline)
{
    uint64_t primary_mode, primary_generation, primary_session;
    uint64_t secondary_mode, secondary_generation, secondary_session;
    CHECK(open_session(primary, &primary_mode, &primary_generation, &primary_session) == 0);
    CHECK(open_session(secondary, &secondary_mode, &secondary_generation,
                       &secondary_session) == 0);

    uint64_t primary_buffer, primary_bytes, secondary_buffer, secondary_bytes;
    CHECK(create_buffer(&privileged, primary_session, 1280, 1024, 5120,
                        &primary_buffer, &primary_bytes) == 0);
    CHECK(create_buffer(&privileged, secondary_session, 1280, 1024, 5120,
                        &secondary_buffer, &secondary_bytes) == 0);
    CHECK(primary_bytes == secondary_bytes && primary_bytes == DISPLAY_MAX_BUFFER_BYTES);
    uint64_t primary_output_bytes = 0, secondary_output_bytes = 0;
    CHECK(display_test_output_bytes(primary, &primary_output_bytes) &&
          primary_output_bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(display_test_output_bytes(secondary, &secondary_output_bytes) &&
          secondary_output_bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(copy_buffer(&privileged, primary_session, primary_buffer,
                      SOURCE_ADDRESS, primary_bytes) == 0);
    CHECK(copy_buffer(&privileged, secondary_session, secondary_buffer,
                      SOURCE_ADDRESS, secondary_bytes) == 0);

    /* A process with valid display capability still cannot use the other
     * output's session to inspect or present its buffer. */
    struct display_buffer_query query;
    CHECK(query_buffer(&privileged, primary_session, secondary_buffer, &query) ==
          -SEYRIX_ERR_ACCESS);
    CHECK(query_buffer(&other, secondary_session, secondary_buffer, &query) ==
          -SEYRIX_ERR_ACCESS);

    display_mock_set_async(true);
    uint64_t primary_sequence = 0, secondary_sequence = 0;
    CHECK(present_with_sequence(&privileged, primary_session, primary_buffer,
                                primary_generation, &primary_sequence) == 0 &&
          primary_sequence);
    CHECK(present_with_sequence(&privileged, secondary_session, secondary_buffer,
                                secondary_generation, &secondary_sequence) == 0 &&
          secondary_sequence && secondary_sequence != primary_sequence);
    CHECK(query_buffer(&privileged, primary_session, primary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_QUEUED);
    CHECK(query_buffer(&privileged, secondary_session, secondary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_QUEUED);

    struct display_backend_completion misattributed = {
        .session_handle = primary_session,
        .output_handle = secondary,
        .buffer_handle = primary_buffer,
        .mode_generation = primary_generation,
        .sequence = primary_sequence,
        .status = 0,
        .active = true,
        .safe_to_reuse = true
    };
    CHECK(display_backend_complete(&misattributed) == -DISPLAY_ERR_STALE);
    CHECK(query_buffer(&privileged, primary_session, primary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_QUEUED);
    CHECK(query_buffer(&privileged, secondary_session, secondary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_QUEUED);

    /* Fail output 0 safely while output 1 remains queued. Its event must keep
     * the output 0 identity, and the independent output 1 completion must
     * still activate its buffer. */
    CHECK(display_mock_complete_next(-SEYRIX_ERR_IO, false, true) == -SEYRIX_ERR_IO);
    struct display_event event;
    CHECK(get_event(&privileged, primary_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_ERROR && event.output_handle == primary &&
          event.buffer_handle == primary_buffer && event.status == SEYRIX_ERR_IO);
    CHECK(query_buffer(&privileged, primary_session, primary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_READY);

    CHECK(display_mock_complete_next(0, true, true) == 0);
    CHECK(get_event(&privileged, secondary_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_PRESENT_COMPLETE && event.output_handle == secondary &&
          event.buffer_handle == secondary_buffer);
    CHECK(query_buffer(&privileged, secondary_session, secondary_buffer, &query) == 0 &&
          query.state == DISPLAY_BUFFER_ACTIVE);

    /* The output-local failure did not poison this output's session. */
    CHECK(present(&privileged, primary_session, primary_buffer, primary_generation) == 0);
    CHECK(display_mock_complete_next(0, true, true) == 0);
    CHECK(get_event(&privileged, primary_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_PRESENT_COMPLETE && event.output_handle == primary &&
          event.buffer_handle == primary_buffer);

    display_mock_set_async(false);
    CHECK(release_session_call(&privileged, primary_session) == 0);
    CHECK(release_session_call(&privileged, secondary_session) == 0);
    CHECK(pmm_free_count() == baseline);

    CHECK(display_test_output_bytes(primary, &primary_output_bytes) && !primary_output_bytes);
    CHECK(display_test_output_bytes(secondary, &secondary_output_bytes) && !secondary_output_bytes);

    /* A local output generation change leaves the other output's generation
     * and connection state untouched. */
    struct display_query_output primary_info, secondary_info;
    CHECK(query_output(&privileged, primary, &primary_info) == 0);
    CHECK(query_output(&privileged, secondary, &secondary_info) == 0);
    CHECK(primary_info.mode_generation == primary_generation &&
          secondary_info.mode_generation == secondary_generation);
    CHECK(display_mock_disconnect(0, false) == 0);
    CHECK(query_output(&privileged, primary, &primary_info) == 0 &&
          primary_info.state == DISPLAY_STATE_DISCONNECTED &&
          primary_info.mode_generation == primary_generation + 1);
    CHECK(query_output(&privileged, secondary, &secondary_info) == 0 &&
          secondary_info.state == DISPLAY_STATE_READY &&
          secondary_info.mode_generation == secondary_generation);
    CHECK(display_mock_disconnect(0, true) == 0);
    CHECK(query_output(&privileged, primary, &primary_info) == 0 &&
          primary_info.state == DISPLAY_STATE_READY &&
          primary_info.mode_generation == primary_generation + 2);
    CHECK(query_output(&privileged, secondary, &secondary_info) == 0 &&
          secondary_info.mode_generation == secondary_generation);

    /* A shared device failure is a shared failure domain and marks both
     * output sessions uncertain with output-specific reset events. */
    CHECK(open_session(primary, &primary_mode, &primary_generation, &primary_session) == 0);
    CHECK(open_session(secondary, &secondary_mode, &secondary_generation,
                       &secondary_session) == 0);
    CHECK(display_backend_device_failed(device_handle) == 0);
    CHECK(query_output(&privileged, primary, &primary_info) == 0 &&
          primary_info.state == DISPLAY_STATE_UNCERTAIN);
    CHECK(query_output(&privileged, secondary, &secondary_info) == 0 &&
          secondary_info.state == DISPLAY_STATE_UNCERTAIN);
    CHECK(get_event(&privileged, primary_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_DEVICE_RESET && event.output_handle == primary &&
          event.status == DISPLAY_ERR_UNCERTAIN);
    CHECK(get_event(&privileged, secondary_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_DEVICE_RESET && event.output_handle == secondary &&
          event.status == DISPLAY_ERR_UNCERTAIN);
    CHECK(release_session_call(&privileged, primary_session) == 0);
    CHECK(release_session_call(&privileged, secondary_session) == 0);
    CHECK(pmm_free_count() == baseline);
    return 0;
}

__declspec(dllexport) int display_host_test(void)
{
    boot_info.hhdm = (uint64_t)(uintptr_t)host_pages - PAGE_SIZE;
    display_init();
    uint64_t baseline = pmm_free_count();
    CHECK(display_mock_initialize() == 0);

    struct process legacy_all = {.pid = 90, .capabilities = PROCESS_CAP_ALL};
    struct syscall_frame denied = {.rdi = DISPLAY_ENUM_DEVICES, .rdx = 0};
    CHECK(display_syscall(&denied, &legacy_all) == -SEYRIX_ERR_ACCESS);

    struct display_enum_device device = {0};
    request_header(&device.header, sizeof(device) - 1);
    CHECK(usercopy_to(REQUEST_ADDRESS, &device, sizeof(device)));
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == -SEYRIX_ERR_INVAL);
    request_header_version(&device.header, sizeof(device), DISPLAY_ABI_VERSION_2);
    CHECK(usercopy_to(REQUEST_ADDRESS, &device, sizeof(device)));
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&device, REQUEST_ADDRESS, sizeof(device)) &&
          device.header.version == DISPLAY_ABI_VERSION_2 && device.total == 1);
    request_header_version(&device.header, sizeof(device), 3);
    CHECK(usercopy_to(REQUEST_ADDRESS, &device, sizeof(device)));
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == -DISPLAY_ERR_NOTSUP);
    request_header(&device.header, sizeof(device)); device.header.flags = 1;
    CHECK(usercopy_to(REQUEST_ADDRESS, &device, sizeof(device)));
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == -SEYRIX_ERR_INVAL);
    request_header(&device.header, sizeof(device) + 8);
    device.header.flags = 0;
    CHECK(usercopy_to(REQUEST_ADDRESS, &device, sizeof(device)));
    memset(host_user + (REQUEST_ADDRESS - USER_BASE) + sizeof(device), 0, 8);
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&device, REQUEST_ADDRESS, sizeof(device)));
    CHECK(device.header.version == DISPLAY_ABI_VERSION && device.total == 1 &&
          device.handle && device.output_count == 3);
    memset(host_user + (REQUEST_ADDRESS - USER_BASE) + sizeof(device), 0x5a, 8);
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, REQUEST_ADDRESS) == -SEYRIX_ERR_INVAL);
    CHECK(call(&privileged, DISPLAY_ENUM_DEVICES, 0, USER_BASE + USER_BYTES + 8) == -SEYRIX_ERR_FAULT);

    struct display_enum_output output = {0};
    request_header(&output.header, sizeof(output)); output.index = 0;
    CHECK(usercopy_to(REQUEST_ADDRESS, &output, sizeof(output)));
    CHECK(call(&privileged, DISPLAY_ENUM_OUTPUTS, device.handle, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&output, REQUEST_ADDRESS, sizeof(output)));
    CHECK(output.total == 3 && output.handle && output.mode_handle &&
          output.mode_generation == 1 && output.width == 1280 && output.height == 1024);
    uint64_t primary = output.handle, primary_mode = output.mode_handle, primary_generation = output.mode_generation;

    struct display_enum_output second_output = {0};
    request_header(&second_output.header, sizeof(second_output)); second_output.index = 1;
    CHECK(usercopy_to(REQUEST_ADDRESS, &second_output, sizeof(second_output)));
    CHECK(call(&privileged, DISPLAY_ENUM_OUTPUTS, device.handle, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&second_output, REQUEST_ADDRESS, sizeof(second_output)));
    uint64_t secondary = second_output.handle;
    struct display_enum_output third_output = {0};
    request_header(&third_output.header, sizeof(third_output)); third_output.index = 2;
    CHECK(usercopy_to(REQUEST_ADDRESS, &third_output, sizeof(third_output)));
    CHECK(call(&privileged, DISPLAY_ENUM_OUTPUTS, device.handle, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&third_output, REQUEST_ADDRESS, sizeof(third_output)));
    uint64_t tertiary = third_output.handle;

    struct display_query_caps caps = {0};
    request_header(&caps.header, sizeof(caps));
    caps.reserved = UINT64_C(0xa5a55a5a12345678);
    CHECK(usercopy_to(REQUEST_ADDRESS, &caps, sizeof(caps)));
    CHECK(call(&privileged, DISPLAY_QUERY_CAPS, primary, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&caps, REQUEST_ADDRESS, sizeof(caps)));
    CHECK((caps.capabilities & DISPLAY_CAP_COPY_SUBMIT) != 0);
    CHECK(!(caps.capabilities & (DISPLAY_CAP_VBLANK_EVENTS | DISPLAY_CAP_HARDWARE_PAGE_FLIP)));
    CHECK(caps.max_buffer_bytes == DISPLAY_MAX_BUFFER_BYTES && caps.event_queue_depth == 32 &&
          caps.reserved == UINT64_C(0xa5a55a5a12345678));

    struct display_query_caps_v2 caps_v2 = {0};
    request_header_version(&caps_v2.header, sizeof(caps_v2), DISPLAY_ABI_VERSION_2);
    caps_v2.object_handle = primary;
    CHECK(usercopy_to(REQUEST_ADDRESS, &caps_v2, sizeof(caps_v2)));
    CHECK(call(&privileged, DISPLAY_QUERY_CAPS, primary, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&caps_v2, REQUEST_ADDRESS, sizeof(caps_v2)) &&
          caps_v2.header.version == DISPLAY_ABI_VERSION_2 && caps_v2.max_width == 3840 &&
          caps_v2.max_height == 2160 && caps_v2.max_stride == 16384 &&
          caps_v2.max_buffer_bytes == UINT64_C(32) * 1024 * 1024 &&
          caps_v2.max_session_bytes == UINT64_C(96) * 1024 * 1024 &&
          caps_v2.max_global_bytes == UINT64_C(112) * 1024 * 1024 &&
          caps_v2.max_combined_display_bytes == UINT64_C(128) * 1024 * 1024 &&
          caps_v2.free_reserve_bytes == DISPLAY_FREE_RESERVE_BYTES && caps_v2.page_size == PAGE_SIZE);

    struct display_enum_mode modes_v1 = {0};
    request_header(&modes_v1.header, sizeof(modes_v1));
    CHECK(usercopy_to(REQUEST_ADDRESS, &modes_v1, sizeof(modes_v1)));
    CHECK(call(&privileged, DISPLAY_ENUM_MODES, primary, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&modes_v1, REQUEST_ADDRESS, sizeof(modes_v1)) && modes_v1.total == 2);
    struct display_enum_mode modes_v2 = {0};
    request_header_version(&modes_v2.header, sizeof(modes_v2), DISPLAY_ABI_VERSION_2);
    modes_v2.index = 4;
    CHECK(usercopy_to(REQUEST_ADDRESS, &modes_v2, sizeof(modes_v2)));
    CHECK(call(&privileged, DISPLAY_ENUM_MODES, primary, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&modes_v2, REQUEST_ADDRESS, sizeof(modes_v2)) && modes_v2.total == 5 &&
          modes_v2.width == 3840 && modes_v2.height == 2160 && modes_v2.handle);

    struct display_session_acquire wrong_version_acquire = {0};
    request_header(&wrong_version_acquire.header, sizeof(wrong_version_acquire));
    wrong_version_acquire.mode_handle = modes_v2.handle;
    wrong_version_acquire.mode_generation = modes_v2.mode_generation;
    CHECK(usercopy_to(REQUEST_ADDRESS, &wrong_version_acquire, sizeof(wrong_version_acquire)));
    CHECK(call(&privileged, DISPLAY_SESSION_ACQUIRE, primary, REQUEST_ADDRESS) == -DISPLAY_ERR_NOTSUP);

    uint64_t ignored, bytes;
    uint64_t v2_mode, v2_generation, v2_session;
    CHECK(open_session_mode_version(primary, DISPLAY_ABI_VERSION_2, 4,
                                    &v2_mode, &v2_generation, &v2_session) == 0);
    CHECK(v2_mode == modes_v2.handle && v2_generation == modes_v2.mode_generation);
    memset(&caps, 0, sizeof(caps)); request_header(&caps.header, sizeof(caps));
    caps.object_handle = v2_session;
    CHECK(usercopy_to(REQUEST_ADDRESS, &caps, sizeof(caps)));
    CHECK(call(&privileged, DISPLAY_QUERY_CAPS, v2_session, REQUEST_ADDRESS) == -DISPLAY_ERR_NOTSUP);
    memset(&caps_v2, 0, sizeof(caps_v2));
    request_header_version(&caps_v2.header, sizeof(caps_v2), DISPLAY_ABI_VERSION_2);
    caps_v2.object_handle = v2_session;
    CHECK(usercopy_to(REQUEST_ADDRESS, &caps_v2, sizeof(caps_v2)));
    CHECK(call(&privileged, DISPLAY_QUERY_CAPS, v2_session, REQUEST_ADDRESS) == 0);
    CHECK(usercopy_from(&caps_v2, REQUEST_ADDRESS, sizeof(caps_v2)) &&
          caps_v2.object_handle == v2_session && caps_v2.header.version == DISPLAY_ABI_VERSION_2);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 15360, &ignored, &bytes) == 0);
    CHECK(bytes == UINT64_C(3840) * 2160 * 4 && pmm_free_count() == baseline - 8100);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 16384, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3841, 2160, 15364, &ignored, &bytes) == -SEYRIX_ERR_INVAL);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 16388, &ignored, &bytes) == -SEYRIX_ERR_INVAL);
    struct display_buffer_query version_mismatch_query;
    CHECK(query_buffer(&privileged, v2_session, ignored, &version_mismatch_query) ==
          -DISPLAY_ERR_NOTSUP);
    uint64_t v2_buffer_a = ignored, v2_buffer_b, v2_buffer_c;
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 15360, &v2_buffer_b, &bytes) == 0);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 15360, &v2_buffer_c, &bytes) == 0);
    CHECK(pmm_free_count() == baseline - 24300);
    CHECK(create_buffer_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 15360, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(release_session_call(&privileged, v2_session) == -DISPLAY_ERR_NOTSUP);

    uint64_t second_v2_mode, second_v2_generation, second_v2_session;
    CHECK(open_session_mode_version(secondary, DISPLAY_ABI_VERSION_2, 3,
                                    &second_v2_mode, &second_v2_generation,
                                    &second_v2_session) == 0);
    CHECK(second_v2_mode && second_v2_generation == v2_generation);
    CHECK(create_buffer_version(&privileged, second_v2_session, DISPLAY_ABI_VERSION_2,
                                3840, 2160, 15360, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(pmm_free_count() == baseline - 24300);
    CHECK(release_session_call_version(&privileged, second_v2_session,
                                       DISPLAY_ABI_VERSION_2) == 0);

    uint64_t coexist_mode, coexist_generation, coexist_session;
    CHECK(open_session(secondary, &coexist_mode, &coexist_generation, &coexist_session) == 0);
    uint64_t coexist_a, coexist_b;
    CHECK(create_buffer(&privileged, coexist_session, 1280, 1024, 5120,
                        &coexist_a, &bytes) == 0);
    CHECK(bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(create_buffer(&privileged, coexist_session, 1280, 1024, 5120,
                        &coexist_b, &bytes) == 0);
    CHECK(bytes == DISPLAY_MAX_BUFFER_BYTES);
    uint64_t output_bytes = 0;
    CHECK(display_test_output_bytes(secondary, &output_bytes) &&
          output_bytes == UINT64_C(2) * DISPLAY_MAX_BUFFER_BYTES);
    uint64_t legacy_global_mode, legacy_global_generation, legacy_global_session;
    CHECK(open_session(tertiary, &legacy_global_mode, &legacy_global_generation,
                       &legacy_global_session) == 0);
    uint64_t legacy_global_a, legacy_global_b;
    CHECK(create_buffer(&privileged, legacy_global_session, 1280, 1024, 5120,
                        &legacy_global_a, &bytes) == 0);
    CHECK(display_test_output_bytes(tertiary, &output_bytes) &&
          output_bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(create_buffer(&privileged, legacy_global_session, 1280, 1024, 5120,
                        &legacy_global_b, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(display_test_output_bytes(tertiary, &output_bytes) &&
          output_bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(destroy_buffer(&privileged, legacy_global_session, legacy_global_a) == 0);
    CHECK(display_test_output_bytes(tertiary, &output_bytes) && !output_bytes);
    CHECK(release_session_call(&privileged, legacy_global_session) == 0);
    CHECK(destroy_buffer(&privileged, coexist_session, coexist_a) == 0);
    CHECK(destroy_buffer(&privileged, coexist_session, coexist_b) == 0);
    CHECK(release_session_call(&privileged, coexist_session) == 0);
    CHECK(display_test_output_bytes(secondary, &output_bytes) && !output_bytes);
    CHECK(pmm_free_count() == baseline - 24300);
    CHECK(destroy_buffer_version(&privileged, v2_session, v2_buffer_a,
                                 DISPLAY_ABI_VERSION_2) == 0);
    CHECK(pmm_free_count() == baseline - 16200);
    CHECK(release_session_call_version(&privileged, v2_session, DISPLAY_ABI_VERSION_2) == 0);
    CHECK(pmm_free_count() == baseline);

    uint64_t mode, generation, session;
    CHECK(open_session(primary, &mode, &generation, &session) == 0);
    CHECK(mode == primary_mode && generation == primary_generation);
    uint64_t second_mode, second_generation, second_session;
    CHECK(open_session(secondary, &second_mode, &second_generation, &second_session) == 0);
    struct display_buffer_query query;
    CHECK(query_buffer(&other, session, 0, &query) == -SEYRIX_ERR_ACCESS);

    uint64_t big_a, big_b;
    CHECK(create_buffer(&privileged, session, 1280, 1024, 5120, &big_a, &bytes) == 0);
    CHECK(bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(create_buffer(&privileged, session, 1280, 1024, 5120, &big_b, &bytes) == 0);
    CHECK(bytes == DISPLAY_MAX_BUFFER_BYTES);
    CHECK(create_buffer(&privileged, session, 1280, 1024, 5120, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(create_buffer(&privileged, session, 1280, 1024, 5124, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(create_buffer(&privileged, session, 1281, 1024, 5124, &ignored, &bytes) == -SEYRIX_ERR_INVAL);
    CHECK(create_buffer(&privileged, session, 1280, 0, 5120, &ignored, &bytes) == -SEYRIX_ERR_INVAL);
    CHECK(create_buffer(&privileged, session, 1280, 1024, 5116, &ignored, &bytes) == -SEYRIX_ERR_INVAL);
    CHECK(destroy_buffer(&privileged, session, big_a) == 0);
    CHECK(destroy_buffer(&privileged, session, big_b) == 0);

    fail_alloc_after = 5;
    CHECK(create_buffer(&privileged, second_session, 800, 600, 3200, &ignored, &bytes) == -SEYRIX_ERR_NOMEM);
    CHECK(pmm_free_count() == baseline);
    uint64_t frame_a, frame_b;
    CHECK(create_buffer(&privileged, second_session, 800, 600, 3200, &frame_a, &bytes) == 0);
    CHECK(bytes == UINT64_C(800) * 600 * 4);
    CHECK(create_buffer(&privileged, second_session, 800, 600, 3200, &frame_b, &bytes) == 0);
    for (uint64_t i = 0; i < bytes; ++i) { host_user[SOURCE_ADDRESS - USER_BASE + i] = (uint8_t)(i * 17u); }
    fail_copy_from_at = SOURCE_ADDRESS + PAGE_SIZE;
    CHECK(copy_buffer(&privileged, second_session, frame_a, SOURCE_ADDRESS, bytes) == -SEYRIX_ERR_FAULT);
    fail_copy_from_at = 0;
    CHECK(query_buffer(&privileged, second_session, frame_a, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_FREE);
    CHECK(copy_buffer(&privileged, second_session, frame_a, SOURCE_ADDRESS, bytes) == 0);
    CHECK(query_buffer(&privileged, second_session, frame_a, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_READY);

    display_mock_fail_next(-SEYRIX_ERR_IO);
    CHECK(present(&privileged, second_session, frame_a, second_generation) == -SEYRIX_ERR_IO);
    CHECK(query_buffer(&privileged, second_session, frame_a, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_READY);
    fail_copy_to_at = REQUEST_ADDRESS;
    CHECK(get_event(&privileged, second_session, REQUEST_ADDRESS, false, 0) == -SEYRIX_ERR_FAULT);
    fail_copy_to_at = 0;
    CHECK(get_event(&privileged, second_session, REQUEST_ADDRESS, false, 0) == 1);
    struct display_event event;
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_ERROR && event.status == SEYRIX_ERR_IO);

    CHECK(present(&privileged, second_session, frame_a, second_generation) == 0);
    CHECK(query_buffer(&privileged, second_session, frame_a, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_ACTIVE);
    CHECK(get_event(&privileged, second_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_PRESENT_COMPLETE);
    CHECK(copy_buffer(&privileged, second_session, frame_b, SOURCE_ADDRESS, bytes) == 0);
    CHECK(present(&privileged, second_session, frame_b, second_generation) == 0);
    CHECK(query_buffer(&privileged, second_session, frame_a, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_FREE);
    CHECK(destroy_buffer(&privileged, second_session, frame_a) == 0);
    CHECK(destroy_buffer(&privileged, second_session, frame_a) == -DISPLAY_ERR_STALE);
    CHECK(destroy_buffer(&privileged, second_session, frame_b) == -SEYRIX_ERR_BUSY);
    CHECK(release_session_call(&privileged, second_session) == 0);
    CHECK(query_buffer(&privileged, second_session, frame_b, &query) == -DISPLAY_ERR_STALE);

    uint64_t mode2, generation2, session2;
    CHECK(open_session(secondary, &mode2, &generation2, &session2) == 0);
    display_test_force_next_generation(DISPLAY_HANDLE_BUFFER, 3, UINT32_MAX);
    uint64_t rollover, rollover_bytes;
    CHECK(create_buffer(&privileged, session2, 800, 600, 3200, &rollover, &rollover_bytes) == 0);
    CHECK((uint32_t)rollover == UINT32_MAX);
    CHECK(destroy_buffer(&privileged, session2, rollover) == 0);
    uint64_t after_rollover;
    CHECK(create_buffer(&privileged, session2, 800, 600, 3200, &after_rollover, &rollover_bytes) == 0);
    CHECK(after_rollover != rollover);
    CHECK(query_buffer(&privileged, session2, rollover, &query) == -DISPLAY_ERR_STALE);
    CHECK(release_session_call(&privileged, session2) == 0);

    uint64_t wait_mode, wait_generation, wait_session;
    CHECK(open_session(secondary, &wait_mode, &wait_generation, &wait_session) == 0);
    uint64_t wait_buffer, wait_bytes;
    CHECK(create_buffer(&privileged, wait_session, 800, 600, 3200, &wait_buffer, &wait_bytes) == 0);
    CHECK(copy_buffer(&privileged, wait_session, wait_buffer, SOURCE_ADDRESS, wait_bytes) == 0);
    display_mock_set_async(true);
    CHECK(present(&privileged, wait_session, wait_buffer, wait_generation) == 0);
    CHECK(query_buffer(&privileged, wait_session, wait_buffer, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_QUEUED);
    block_hook = complete_for_wait;
    CHECK(get_event(&privileged, wait_session, REQUEST_ADDRESS, true, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_PRESENT_COMPLETE);
    CHECK(get_event(&privileged, wait_session, REQUEST_ADDRESS, true, 20000000) == -DISPLAY_ERR_TIMEOUT);
    CHECK(release_session_call(&privileged, wait_session) == 0);
    display_mock_set_async(false);

    uint64_t exit_mode, exit_generation, exit_session;
    CHECK(open_session(secondary, &exit_mode, &exit_generation, &exit_session) == 0);
    uint64_t exit_a, exit_bytes;
    CHECK(create_buffer(&privileged, exit_session, 800, 600, 3200, &exit_a, &exit_bytes) == 0);
    CHECK(copy_buffer(&privileged, exit_session, exit_a, SOURCE_ADDRESS, exit_bytes) == 0);
    CHECK(present(&privileged, exit_session, exit_a, exit_generation) == 0);
    display_cleanup(privileged.pid);
    CHECK(display_reap(privileged.pid));
    CHECK(pmm_free_count() == baseline);
    display_mock_set_async(false);

    uint64_t disconnect_mode, disconnect_generation, disconnect_session;
    CHECK(open_session(primary, &disconnect_mode, &disconnect_generation, &disconnect_session) == 0);
    uint64_t disconnect_buffer, disconnect_bytes;
    CHECK(create_buffer(&privileged, disconnect_session, 1280, 1024, 5120,
                        &disconnect_buffer, &disconnect_bytes) == 0);
    CHECK(copy_buffer(&privileged, disconnect_session, disconnect_buffer,
                      SOURCE_ADDRESS, disconnect_bytes) == 0);
    CHECK(present(&privileged, disconnect_session, disconnect_buffer, disconnect_generation) == 0);
    CHECK(get_event(&privileged, disconnect_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_PRESENT_COMPLETE);
    CHECK(display_mock_disconnect(0, false) == 0);
    CHECK(query_buffer(&privileged, disconnect_session, disconnect_buffer, &query) == 0);
    CHECK(query.state == DISPLAY_BUFFER_UNCERTAIN);
    CHECK(present(&privileged, disconnect_session, disconnect_buffer, disconnect_generation) ==
          -DISPLAY_ERR_DISCONNECTED);
    CHECK(get_event(&privileged, disconnect_session, REQUEST_ADDRESS, false, 0) == 1);
    CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
    CHECK(event.type == DISPLAY_EVENT_OUTPUT_DISCONNECTED);
    CHECK(display_mock_disconnect(0, true) == 0);
    CHECK(release_session_call(&privileged, disconnect_session) == 0);
    struct display_session_acquire stale_mode = {0};
    request_header(&stale_mode.header, sizeof(stale_mode));
    CHECK(disconnect_mode == primary_mode && disconnect_generation == primary_generation);
    stale_mode.mode_handle = primary_mode; stale_mode.mode_generation = primary_generation;
    CHECK(usercopy_to(REQUEST_ADDRESS, &stale_mode, sizeof(stale_mode)));
    CHECK(call(&privileged, DISPLAY_SESSION_ACQUIRE, primary, REQUEST_ADDRESS) == -DISPLAY_ERR_STALE);

    uint64_t overflow_mode, overflow_generation, overflow_session;
    CHECK(open_session(secondary, &overflow_mode, &overflow_generation, &overflow_session) == 0);
    uint64_t over_a, over_b, over_bytes;
    CHECK(create_buffer(&privileged, overflow_session, 800, 600, 3200, &over_a, &over_bytes) == 0);
    CHECK(create_buffer(&privileged, overflow_session, 800, 600, 3200, &over_b, &over_bytes) == 0);
    bool saturated = false;
    for (uint32_t i = 0; i < 40; ++i) {
        uint64_t buffer = (i & 1u) ? over_b : over_a;
        if (copy_buffer(&privileged, overflow_session, buffer, SOURCE_ADDRESS, over_bytes)) { saturated = true; break; }
        if (present(&privileged, overflow_session, buffer, overflow_generation)) { saturated = true; break; }
    }
    CHECK(saturated);
    uint32_t drained = 0;
    for (;;) {
        int64_t result = get_event(&privileged, overflow_session, REQUEST_ADDRESS, false, 0);
        if (!result) { break; }
        CHECK(result == 1);
        CHECK(usercopy_from(&event, REQUEST_ADDRESS, sizeof(event)));
        if (event.type == DISPLAY_EVENT_OVERFLOW) { break; }
        ++drained;
    }
    CHECK(drained == DISPLAY_EVENT_QUEUE_DEPTH);
    CHECK(event.type == DISPLAY_EVENT_OVERFLOW && event.lost_count > 0);
    CHECK(release_session_call(&privileged, overflow_session) == 0);
    CHECK(pmm_free_count() == baseline);
    int isolation_result = validate_two_output_completion_isolation(
        device.handle, primary, tertiary, baseline);
    if (isolation_result) { return isolation_result; }
    CHECK(validate_atomic_two_output_registration() == 0);
    for (uint32_t cycle = 0; cycle < 2; ++cycle) {
        CHECK(display_mock_shutdown() == 0);
        uint32_t device_count = 0, output_count = 0;
        display_test_registration_counts(&device_count, &output_count);
        CHECK(device_count == 0 && output_count == 0 && pmm_free_count() == baseline);
        CHECK(display_mock_initialize() == 0);
        display_test_registration_counts(&device_count, &output_count);
        CHECK(device_count == 1 && output_count == 3);
        CHECK(display_mock_shutdown() == 0);
        display_test_registration_counts(&device_count, &output_count);
        CHECK(device_count == 0 && output_count == 0 && pmm_free_count() == baseline);
    }
    return 0;
}
