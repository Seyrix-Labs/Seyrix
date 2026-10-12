#ifndef SEYRIX_TIME_H
#define SEYRIX_TIME_H
#include <stdbool.h>
#include <stdint.h>
/* Timer owns its IRQ and PIT channel 0 until shutdown. Init/shutdown IF=0,
 * outside callbacks. Snapshots safe in ordinary/IRQ context, never NMI.
 * Time is elapsed delivered periods, not wall time; masked intervals are lost. */
bool timer_init(void);
bool timer_shutdown(void);
uint64_t kernel_ticks(void);
uint64_t kernel_time_ns(void);
uint64_t timer_period_ns(void);
/* Benchmark-only finite calibration; latches the owned channel-0 counter,
 * never reprograms its divisor/mode or modifies interrupt delivery. */
uint64_t timer_benchmark_tsc_hz(void);
/* Single-CPU diagnostic clock only. Initialize once with IF clear after PIT
 * setup. Validated invariant TSC/RDTSCP or delivered-PIT fallback; never NMI.
 * Does not replace timeout/scheduling time or reprogram any hardware timer. */
void latency_clock_init(void);
uint64_t latency_time_ns(void);
uint64_t latency_clock_resolution_ns(void);
uint64_t latency_clock_tsc_hz(void);
void phase2_self_test(void);
void phase2_live_test(void);
void timer_mask_self_test(void);
#endif
