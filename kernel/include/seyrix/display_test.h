#ifndef SEYRIX_DISPLAY_TEST_H
#define SEYRIX_DISPLAY_TEST_H
#ifndef SEYRIX_DISPLAY_TEST
#error "Display test hooks require the isolated SEYRIX_DISPLAY_TEST profile."
#endif
#include <seyrix/display.h>

int64_t display_mock_initialize(void);
int64_t display_mock_shutdown(void);
void display_mock_fail_next(int64_t error);
void display_mock_set_async(bool enabled);
int64_t display_mock_complete_next(int64_t status, bool active, bool safe_to_reuse);
int64_t display_mock_disconnect(uint32_t output_index, bool connected);
void display_test_boot(void);
void display_test_counts(uint32_t *devices, uint32_t *outputs);
int64_t display_test_unregister_all(void);
bool display_test_device_used(uint32_t slot);
bool display_test_output_used(uint32_t slot);
#endif
