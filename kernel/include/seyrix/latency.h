#ifndef SEYRIX_LATENCY_H
#define SEYRIX_LATENCY_H
#include <seyrix/graphics_abi.h>
/* Fixed storage, no allocation/sorting in IRQ context. Quantiles are upper
 * bounds in powers-of-two microsecond buckets; final bucket is unbounded. */
#define LATENCY_BUCKETS 24u
struct latency_histogram { uint64_t buckets[LATENCY_BUCKETS], count, maximum; };
static inline void latency_sample(struct latency_histogram *h,uint64_t ns)
{
    unsigned int bucket=0; uint64_t bound=1000;
    while(bucket<LATENCY_BUCKETS-1 && ns>bound) { ++bucket; bound*=2; }
    if(h->count==UINT64_MAX) { return; }
    ++h->count; ++h->buckets[bucket]; if(ns>h->maximum) { h->maximum=ns; }
}
static inline uint64_t latency_quantile(const struct latency_histogram *h,unsigned int percent)
{
    if(!h->count) { return 0; }
    uint64_t rank=(h->count/100)*percent+((h->count%100)*percent+99)/100, sum=0;
    for(unsigned int i=0;i<LATENCY_BUCKETS;++i) {
        sum+=h->buckets[i];
        if(sum>=rank) { return i==LATENCY_BUCKETS-1 ? UINT64_MAX : UINT64_C(1000)<<i; }
    }
    return UINT64_MAX;
}
static inline struct gfx_latency_stage latency_snapshot(const struct latency_histogram *h)
{ return (struct gfx_latency_stage){h->count,latency_quantile(h,50),latency_quantile(h,95),h->maximum}; }
#endif
