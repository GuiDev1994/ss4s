#include "aurora_decode_latency.h"

#include <string.h>

#define NS_PER_MS 1000000ULL

void AuroraDecodeLatencyReset(AuroraDecodeLatency *self) {
    memset(self, 0, sizeof(*self));
}

void AuroraDecodeLatencyFed(AuroraDecodeLatency *self, uint64_t ptsMs, uint64_t nowUs) {
    const unsigned slot = (self->head + self->count) % AURORA_DECODE_LATENCY_FRAMES;
    self->frames[slot].pts = ptsMs;
    self->frames[slot].fedUs = nowUs;
    if (self->count < AURORA_DECODE_LATENCY_FRAMES) {
        self->count++;
    } else {
        self->head = (self->head + 1) % AURORA_DECODE_LATENCY_FRAMES;
    }
}

bool AuroraDecodeLatencyDecoded(AuroraDecodeLatency *self, uint64_t pts, uint64_t nowUs) {
    for (unsigned i = 0; i < self->count; i++) {
        const unsigned slot = (self->head + i) % AURORA_DECODE_LATENCY_FRAMES;
        const uint64_t fed = self->frames[slot].pts;
        if (fed != pts && fed * NS_PER_MS != pts) {
            continue;
        }
        const uint64_t fedUs = self->frames[slot].fedUs;
        self->lastUs = (uint32_t) (nowUs > fedUs ? nowUs - fedUs : 0);
        self->sumUs += self->lastUs;
        self->decoded++;
        self->head = (slot + 1) % AURORA_DECODE_LATENCY_FRAMES;
        self->count -= i + 1;
        return true;
    }
    self->unmatched++;
    return false;
}

bool AuroraDecodeLatencyTake(AuroraDecodeLatency *self, uint32_t *averageUs) {
    if (self->decoded == 0) {
        return false;
    }
    *averageUs = (uint32_t) (self->sumUs / self->decoded);
    self->sumUs = 0;
    self->decoded = 0;
    return true;
}
