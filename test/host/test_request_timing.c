/* Regression test for the split-pool crash (1.2.0-costean.2): the first plain stratum result
 * (mining.authorize, id 3) was looked up in a timing table that did not exist when split mode
 * was on, which dereferenced NULL + 3 entries. Run with AddressSanitizer. */
#include <stdio.h>
#include <stdint.h>
#include "../../components/stratum/request_timing.c"
#include "../../main/pool_split_core.c"

static int g_fail;
#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

int main(void)
{
    /* 1. Before init (exactly what split mode did): every call must be safe. */
    EXPECT(request_timing_take_ms(1, 1000) < 0);
    EXPECT(request_timing_take_ms(2, 1000) < 0);
    EXPECT(request_timing_take_ms(3, 1000) < 0);   /* authorize result: crashed here */
    EXPECT(request_timing_take_ms(-1, 1000) < 0);
    request_timing_stamp(5, 10);
    request_timing_clear();
    EXPECT(request_timing_take_ms(5, 20) < 0);

    /* 2. After init: stamped ids report a time once, others report -1. */
    EXPECT(request_timing_init() == 0);
    EXPECT(request_timing_init() == 0);            /* idempotent */
    EXPECT(request_timing_take_ms(3, 5000) < 0);   /* authorize was never stamped */
    request_timing_stamp(7, 1000000);
    float ms = request_timing_take_ms(7, 1250000);
    EXPECT(ms > 249.9f && ms < 250.1f);
    EXPECT(request_timing_take_ms(7, 1300000) < 0); /* only once */
    request_timing_stamp(0, 1);                     /* id 0 ignored */
    EXPECT(request_timing_take_ms(0, 2) < 0);
    request_timing_stamp(5000, 1000);               /* large id wraps inside the table */
    EXPECT(request_timing_take_ms(5000, 2000) >= 0);

    /* 3. Per-pool uid blocks never overlap in the 1024-entry table, also across wraps. */
    int counter[COSTEAN_MAX_SPLIT_POOLS] = {1, 1, 1, 1};
    int first[COSTEAN_MAX_SPLIT_POOLS];
    for (int s = 0; s < COSTEAN_MAX_SPLIT_POOLS; s++) {
        first[s] = pool_split_next_uid(s, &counter[s]);
    }
    EXPECT(first[0] == 1 && first[1] == 257 && first[2] == 513 && first[3] == 769);
    for (int round = 0; round < 3000; round++) {
        for (int s = 0; s < COSTEAN_MAX_SPLIT_POOLS; s++) {
            int id = pool_split_next_uid(s, &counter[s]);
            EXPECT(id >= s * 256 + 1 && id <= s * 256 + 255);
            EXPECT(id % MAX_REQUEST_IDS == id);          /* distinct table entry per id */
        }
    }
    /* A share submitted on pool 1 must not clear a pending share on pool 0 with the same counter. */
    int c0 = 10, c1 = 10;
    int id0 = pool_split_next_uid(0, &c0), id1 = pool_split_next_uid(1, &c1);
    request_timing_stamp(id0, 100); request_timing_stamp(id1, 200);
    EXPECT(request_timing_take_ms(id1, 300) >= 0);
    EXPECT(request_timing_take_ms(id0, 300) >= 0);
    int bad = 0; EXPECT(pool_split_next_uid(9, &bad) >= 1);

    /* 4. One ASIC mask for all pools: AND of the active pools, 0 if any has no version rolling. */
    uint32_t masks[3] = {0x1fffe000u, 0x0u, 0x1fff0000u};
    bool act[3] = {true, false, false};
    EXPECT(pool_split_common_mask(masks, act, 3) == 0x1fffe000u);
    act[2] = true;
    EXPECT(pool_split_common_mask(masks, act, 3) == 0x1fff0000u);
    act[1] = true;
    EXPECT(pool_split_common_mask(masks, act, 3) == 0);
    act[0] = act[1] = act[2] = false;
    EXPECT(pool_split_common_mask(masks, act, 3) == 0);

    request_timing_free();
    EXPECT(request_timing_take_ms(3, 1) < 0);
    if (g_fail) { fprintf(stderr, "%d failure(s)\n", g_fail); return 1; }
    printf("request_timing + split uid blocks: ok\n");
    return 0;
}
