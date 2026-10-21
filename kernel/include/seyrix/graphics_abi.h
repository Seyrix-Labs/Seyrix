#ifndef SEYRIX_GRAPHICS_ABI_H
#define SEYRIX_GRAPHICS_ABI_H
#include <stdint.h>
#define SEYRIX_SYS_GRAPHICS 22u
#define GFX_QUERY 0u
#define GFX_ACQUIRE 1u
#define GFX_RELEASE 2u
#define GFX_CREATE 3u
#define GFX_DESTROY 4u
#define GFX_PRESENT 5u
#define GFX_EVENT 6u
#define GFX_WAIT 8u
#define GFX_WAIT_ANY 17u
#define GFX_WAIT_GRAPHICS 1u
#define GFX_WAIT_IPC 2u
#define GFX_WAIT_SOURCES (GFX_WAIT_GRAPHICS | GFX_WAIT_IPC)
/* Wait on a bounded set of owned IPC handles plus optional graphics input.
 * The legacy single-handle GFX_WAIT_IPC source remains unchanged. */
#define GFX_WAIT_IPC_SET 4u
#define GFX_WAIT_IPC_SET_MAX 3u
#define GFX_CLOCK 9u
#define GFX_RENDER_TIME 10u
#define GFX_DIAGNOSTICS 11u
#define GFX_FRAME_TIME 12u
#define GFX_LATENCY_DIAGNOSTICS 13u
#define GFX_CREATE_FRAME 18u
#define GFX_EVENT_RECEIVED 14u
#define GFX_CURSOR_DONE 15u
#define GFX_PRESENT_BYTES 19u
#define GFX_STAGE_PARSE 0u
#define GFX_STAGE_ENQUEUE 1u
#define GFX_STAGE_WAKE 2u
#define GFX_STAGE_AGE 3u
#define GFX_STAGE_RECEIVE 4u
#define GFX_STAGE_RENDER 5u
#define GFX_STAGE_COPY 6u
#define GFX_STAGE_PRESENT 7u
#define GFX_STAGE_CURSOR 8u
#define GFX_STAGE_REARM 9u
#define GFX_LATENCY_STAGES 10u
#define GFX_XRGB8888 1u
#define GFX_SURFACES 4u
/* Existing surfaces remain bounded to routine damage tiles. The separate
 * frame-surface operation permits one complete, precomposed Aero startup
 * frame while keeping all other clients on the original limits. */
#define GFX_WIDTH_MAX 256u
#define GFX_HEIGHT_MAX 128u
#define GFX_FRAME_WIDTH_MAX 768u
#define GFX_FRAME_HEIGHT_MAX 512u
#define GFX_QUEUE 128u
#define GFX_KEY 1u
#define GFX_MOVE 2u
#define GFX_BUTTON 3u
#define GFX_DISCONNECT 4u
#define GFX_RESYNC 5u
#define GFX_SCROLL 6u
#define GFX_KEYBOARD 1u
#define GFX_MOUSE 2u
struct gfx_display { uint32_t width, height, format, surface_width, surface_height, reserved; };
struct gfx_surface { uint64_t buffer; uint32_t width, height, stride, format; };
struct gfx_present { uint64_t handle; int32_t x, y; };
struct gfx_event { uint64_t sequence, dropped; uint32_t type, code; int32_t x, y; uint32_t buttons, value; };
struct gfx_ipc_wait_set { uint32_t count, reserved; uint64_t handles[GFX_WAIT_IPC_SET_MAX]; };
/* Diagnostic clock: validated invariant TSC when available, delivered PIT
 * otherwise. Zero never proves zero physical latency. Existing ABI retained. */
struct gfx_diagnostics {
    uint64_t queue_peak, event_age_max_ns, coalesced, dropped;
    uint64_t report_interval_min_ns, report_interval_max_ns, report_intervals;
    uint64_t presentations, submitted_pixels, present_max_ns, render_max_ns;
    uint64_t frame_max_ns, clock_period_ns;
};
struct gfx_latency_stage { uint64_t count, p50_upper_ns, p95_upper_ns, max_ns; };
struct gfx_latency_diagnostics {
    uint64_t resolution_ns, tsc_hz;
    struct gfx_latency_stage stages[GFX_LATENCY_STAGES];
};
#ifdef __cplusplus
#define SEYRIX_GFX_STATIC_ASSERT static_assert
#else
#define SEYRIX_GFX_STATIC_ASSERT _Static_assert
#endif
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_latency_diagnostics)==336, "Latency diagnostic ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_diagnostics)==104, "Diagnostic ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_display)==24, "Display ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_surface)==24, "Surface ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_present)==16, "Present ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_event)==40, "Event ABI");
SEYRIX_GFX_STATIC_ASSERT(sizeof(struct gfx_ipc_wait_set)==32, "IPC wait set ABI");
#undef SEYRIX_GFX_STATIC_ASSERT
#endif
