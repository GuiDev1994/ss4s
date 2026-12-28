#include "../modules/webos/common/aurora_decode_latency.h"

#undef NDEBUG
#include <assert.h>

static AuroraDecodeLatency latency;

int main(void) {
    uint32_t us = 0;
    AuroraDecodeLatencyReset(&latency);
    assert(!AuroraDecodeLatencyTake(&latency, &us));

    /* Average over the frames that came out, then a clean window. */
    AuroraDecodeLatencyFed(&latency, 100, 1000);
    AuroraDecodeLatencyFed(&latency, 108, 9000);
    assert(AuroraDecodeLatencyDecoded(&latency, 100, 6000));
    assert(AuroraDecodeLatencyDecoded(&latency, 108, 16000));
    assert(AuroraDecodeLatencyTake(&latency, &us) && us == 6000);
    assert(!AuroraDecodeLatencyTake(&latency, &us));

    /* The same timestamp in nanoseconds. */
    AuroraDecodeLatencyFed(&latency, 116, 20000);
    assert(AuroraDecodeLatencyDecoded(&latency, 116000000ULL, 25000));
    assert(AuroraDecodeLatencyTake(&latency, &us) && us == 5000);

    /* A frame the decoder dropped is forgotten; an unknown one changes nothing. */
    AuroraDecodeLatencyFed(&latency, 124, 30000);
    AuroraDecodeLatencyFed(&latency, 132, 38000);
    assert(!AuroraDecodeLatencyDecoded(&latency, 999, 39000) && latency.unmatched == 1);
    assert(AuroraDecodeLatencyDecoded(&latency, 132, 42000));
    assert(!AuroraDecodeLatencyDecoded(&latency, 124, 43000));
    assert(AuroraDecodeLatencyTake(&latency, &us) && us == 4000);

    /* Two frames in the same millisecond pair in order. */
    AuroraDecodeLatencyFed(&latency, 140, 50000);
    AuroraDecodeLatencyFed(&latency, 140, 50400);
    assert(AuroraDecodeLatencyDecoded(&latency, 140, 55000));
    assert(AuroraDecodeLatencyDecoded(&latency, 140, 55400));
    assert(AuroraDecodeLatencyTake(&latency, &us) && us == 5000);

    /* Overflow keeps the newest frames. */
    for (unsigned i = 0; i < 700; i++) {
        AuroraDecodeLatencyFed(&latency, 1000 + i, 100000 + i);
    }
    assert(latency.count == AURORA_DECODE_LATENCY_FRAMES);
    assert(!AuroraDecodeLatencyDecoded(&latency, 1000, 200000));
    assert(AuroraDecodeLatencyDecoded(&latency, 1699, 100699 + 7000));
    assert(latency.count == 0);
    assert(AuroraDecodeLatencyTake(&latency, &us) && us == 7000);
    return 0;
}
