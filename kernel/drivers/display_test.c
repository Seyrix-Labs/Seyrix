#include <seyrix/display_test.h>
#include <seyrix/log.h>
#include <seyrix/pmm.h>
#include <seyrix/process.h>
#include <seyrix/panic.h>
#include <seyrix/syscall.h>

void display_test_counts(uint32_t *device_count, uint32_t *output_count)
{
    uint32_t devices = 0, outputs = 0;
    for (uint32_t i = 0; i < DISPLAY_MAX_DEVICES; ++i) { devices += display_test_device_used(i); }
    for (uint32_t i = 0; i < DISPLAY_MAX_OUTPUTS; ++i) { outputs += display_test_output_used(i); }
    if (device_count) { *device_count = devices; }
    if (output_count) { *output_count = outputs; }
}

void display_test_boot(void)
{
    uint64_t baseline = pmm_free_count();
    struct process unprivileged = {.pid = 0x9f1};
    struct syscall_frame frame = {.rdi = DISPLAY_ENUM_DEVICES, .rdx = 0};
    if (display_syscall(&frame, &unprivileged) != -SEYRIX_ERR_ACCESS) {
        kernel_panic("Display test capability isolation");
    }
    if (display_mock_initialize()) { kernel_panic("Display mock initialization"); }
    uint32_t devices = 0, outputs = 0;
    display_test_counts(&devices, &outputs);
    if (devices != 1 || outputs != 2) { kernel_panic("Display mock inventory"); }
    if (display_mock_shutdown()) { kernel_panic("Display mock shutdown"); }
    display_test_counts(&devices, &outputs);
    if (devices || outputs || pmm_free_count() != baseline) { kernel_panic("Display mock recovery"); }
    log_text("PASS: Phase9G1 isolated mock backend registration, two-output inventory, capability denial, teardown and PMM recovery.\n");
}
