#ifndef REQUEST_TIMING_H_
#define REQUEST_TIMING_H_

#include <stdbool.h>
#include <stdint.h>

/* Per-request send timestamps, used to tell a share-submit response (has a timestamp) from
 * other results (authorize, suggest_difficulty, ...). Pure C so it can be unit tested on the
 * host. Every function is safe to call before request_timing_init() and with any id. */

#define MAX_REQUEST_IDS 1024

typedef struct RequestTiming
{
    int64_t timestamp_us;
    bool tracking;
} RequestTiming;

/* Allocate the table once (idempotent). Returns 0 on success, -1 if out of memory. */
int request_timing_init(void);
void request_timing_clear(void);
void request_timing_free(void);

/* Remember when request_id was sent. Ignored for ids < 1 or when the table does not exist. */
void request_timing_stamp(int request_id, int64_t timestamp_us);

/* Milliseconds since request_id was stamped and stop tracking it, or -1.0 if it was never
 * stamped (or already answered, or the table does not exist). */
float request_timing_take_ms(int request_id, int64_t receive_time_us);

#endif /* REQUEST_TIMING_H_ */
