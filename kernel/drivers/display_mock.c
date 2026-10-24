#include <seyrix/display_test.h>
#include <seyrix/abi.h>
#include <seyrix/memory.h>

struct mock_pending {
    bool used;
    struct display_submit_request request;
};

static const struct display_backend_ops mock_ops;
static uint64_t mock_device, mock_outputs[3], mock_active[DISPLAY_MAX_OUTPUTS];
static uint64_t mock_owner_session[DISPLAY_MAX_OUTPUTS];
static struct mock_pending pending[DISPLAY_MAX_OUTPUTS];
static int64_t fail_next;
static bool initialized, asynchronous;

static int64_t mock_validate(void *context, uint64_t output_handle, uint64_t mode_handle,
                             const struct display_mode_spec *mode)
{
    (void)context; (void)output_handle; (void)mode_handle;
    if (!mode || !mode->width || !mode->height || mode->format != DISPLAY_FORMAT_XRGB8888) {
        return -SEYRIX_ERR_INVAL;
    }
    return 0;
}

static int64_t mock_prepare(void *context, uint64_t output_handle, uint32_t width,
                            uint32_t height, uint32_t stride, uint32_t format,
                            uint64_t byte_size)
{
    (void)context; (void)output_handle; (void)height; (void)stride;
    if (!width || format != DISPLAY_FORMAT_XRGB8888 ||
        byte_size > DISPLAY_V2_MAX_BUFFER_BYTES) { return -SEYRIX_ERR_INVAL; }
    return 0;
}

static int output_index_from_handle(uint64_t handle)
{
    for (uint32_t i = 0; i < 3; ++i) { if (mock_outputs[i] == handle) { return (int)i; } }
    return -1;
}

static int64_t mock_finish(const struct display_submit_request *request, int64_t status,
                           bool active, bool safe_to_reuse)
{
    int index = output_index_from_handle(request->output_handle);
    if (index < 0) { return -DISPLAY_ERR_STALE; }
    uint64_t released = active ? mock_active[index] : 0;
    struct display_backend_completion completion = {
        .session_handle = request->session_handle,
        .output_handle = request->output_handle,
        .buffer_handle = request->buffer_handle,
        .released_buffer_handle = released,
        .mode_generation = request->mode_generation,
        .sequence = request->sequence,
        .status = status,
        .active = active,
        .safe_to_reuse = safe_to_reuse
    };
    int64_t rc = display_backend_complete(&completion);
    if (!rc && active) {
        mock_active[index] = request->buffer_handle;
        mock_owner_session[index] = request->session_handle;
    }
    return rc;
}

static int64_t mock_submit(void *context, const struct display_submit_request *request)
{
    (void)context;
    if (fail_next) { int64_t rc = fail_next; fail_next = 0; return rc; }
    if (asynchronous) {
        int index = output_index_from_handle(request->output_handle);
        if (index < 0) { return -DISPLAY_ERR_STALE; }
        if (pending[index].used) { return -SEYRIX_ERR_BUSY; }
        pending[index].used = true; pending[index].request = *request;
        return 0;
    }
    return mock_finish(request, 0, true, true);
}

static int64_t mock_quiesce(void *context, uint64_t session_handle)
{
    (void)context;
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        if (pending[i].used && pending[i].request.session_handle == session_handle) {
            pending[i].used = false;
        }
        if (mock_owner_session[i] == session_handle) {
            mock_active[i] = 0; mock_owner_session[i] = 0;
        }
    }
    return 0;
}

static const struct display_backend_ops mock_ops = {
    mock_validate, mock_prepare, mock_submit, mock_quiesce
};

int64_t display_mock_initialize(void)
{
    if (initialized) { return -SEYRIX_ERR_EXIST; }
    const struct display_device_spec device = {
        UINT64_C(0x4d4f434b00000001), DISPLAY_CAP_COPY_SUBMIT,
        DISPLAY_BACKEND_MOCK, "mock"
    };
    int64_t rc = display_register_device(&device, &mock_ops, 0, &mock_device);
    if (rc) { return rc; }
    const struct display_output_spec primary = {
        UINT64_C(0x4d4f434b00000101), DISPLAY_CAP_COPY_SUBMIT, 5,
        {
            {1280, 1024, 5120, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {1280, 800, 5120, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {1920, 1080, 7680, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {2560, 1440, 10240, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {3840, 2160, 15360, DISPLAY_FORMAT_XRGB8888, 0, 0}
        }
    };
    const struct display_output_spec secondary = {
        UINT64_C(0x4d4f434b00000102), DISPLAY_CAP_COPY_SUBMIT, 4,
        {
            {800, 600, 3200, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {640, 480, 2560, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {1280, 1024, 5120, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {3840, 2160, 15360, DISPLAY_FORMAT_XRGB8888, 0, 0}
        }
    };
    const struct display_output_spec tertiary = {
        UINT64_C(0x4d4f434b00000103), DISPLAY_CAP_COPY_SUBMIT, 2,
        {
            {1280, 1024, 5120, DISPLAY_FORMAT_XRGB8888, 0, 0},
            {3840, 2160, 15360, DISPLAY_FORMAT_XRGB8888, 0, 0}
        }
    };
    rc = display_register_output(mock_device, &primary, &mock_outputs[0]);
    if (!rc) { rc = display_register_output(mock_device, &secondary, &mock_outputs[1]); }
    if (!rc) { rc = display_register_output(mock_device, &tertiary, &mock_outputs[2]); }
    if (rc) {
        (void)display_test_unregister_all();
        mock_device = 0; memset(mock_outputs, 0, sizeof(mock_outputs));
        return rc;
    }
    memset(mock_active, 0, sizeof(mock_active));
    memset(mock_owner_session, 0, sizeof(mock_owner_session));
    memset(pending, 0, sizeof(pending));
    fail_next = 0; asynchronous = false; initialized = true;
    return 0;
}

int64_t display_mock_shutdown(void)
{
    if (!initialized) { return 0; }
    int64_t rc = display_test_unregister_all();
    if (rc) { return rc; }
    initialized = false; mock_device = 0;
    memset(mock_outputs, 0, sizeof(mock_outputs));
    memset(mock_active, 0, sizeof(mock_active));
    memset(mock_owner_session, 0, sizeof(mock_owner_session));
    memset(pending, 0, sizeof(pending));
    fail_next = 0; asynchronous = false;
    return 0;
}

void display_mock_fail_next(int64_t error)
{ fail_next = error ? error : -SEYRIX_ERR_IO; }

void display_mock_set_async(bool enabled)
{ asynchronous = enabled; }

int64_t display_mock_complete_next(int64_t status, bool active, bool safe_to_reuse)
{
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
        if (!pending[i].used) { continue; }
        struct display_submit_request request = pending[i].request;
        pending[i].used = false;
        return mock_finish(&request, status, active, safe_to_reuse);
    }
    return -SEYRIX_ERR_NOENT;
}

int64_t display_mock_disconnect(uint32_t output_index, bool connected)
{
    if (!initialized || output_index >= 3) { return -SEYRIX_ERR_INVAL; }
    if (!connected) {
        for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) {
            if (pending[i].used && pending[i].request.output_handle == mock_outputs[output_index]) {
                pending[i].used = false;
            }
        }
        mock_active[output_index] = 0; mock_owner_session[output_index] = 0;
    }
    return display_backend_output_changed(mock_outputs[output_index], connected);
}
