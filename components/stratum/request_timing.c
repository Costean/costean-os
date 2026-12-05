#include "request_timing.h"

#include <stdlib.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

static RequestTiming *s_timings = NULL;

int request_timing_init(void)
{
    if (s_timings) {
        return 0;
    }
#ifdef ESP_PLATFORM
    s_timings = heap_caps_calloc(MAX_REQUEST_IDS, sizeof(RequestTiming), MALLOC_CAP_SPIRAM);
#else
    s_timings = calloc(MAX_REQUEST_IDS, sizeof(RequestTiming));
#endif
    return s_timings ? 0 : -1;
}

void request_timing_clear(void)
{
    if (!s_timings) {
        return;
    }
    for (int i = 0; i < MAX_REQUEST_IDS; i++) {
        s_timings[i].timestamp_us = 0;
        s_timings[i].tracking = false;
    }
}

void request_timing_free(void)
{
    free(s_timings);
    s_timings = NULL;
}

void request_timing_stamp(int request_id, int64_t timestamp_us)
{
    if (!s_timings || request_id < 1) {
        return;
    }
    RequestTiming *t = &s_timings[request_id % MAX_REQUEST_IDS];
    t->timestamp_us = timestamp_us;
    t->tracking = true;
}

float request_timing_take_ms(int request_id, int64_t receive_time_us)
{
    /* The split-pool crash: with two pools the single-pool task never ran, so this table was
     * NULL and the first plain result (mining.authorize) dereferenced NULL + 3 * sizeof. */
    if (!s_timings || request_id < 0) {
        return -1.0f;
    }
    RequestTiming *t = &s_timings[request_id % MAX_REQUEST_IDS];
    if (!t->tracking) {
        return -1.0f;
    }
    float ms = (float) (receive_time_us - t->timestamp_us) / 1000.0f;
    t->tracking = false;
    return ms;
}
