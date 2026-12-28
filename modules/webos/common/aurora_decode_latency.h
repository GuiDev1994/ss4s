#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Pairs each frame handed to the decoder with the same frame coming out of it, by timestamp.
 * No locking and no clock of its own: the caller provides both.
 */
/** Past this many frames inside the decoder nothing can be matched any more: over 4 s at 120 fps. */
#define AURORA_DECODE_LATENCY_FRAMES 512

typedef struct AuroraDecodeLatency {
    struct {
        uint64_t pts;
        uint64_t fedUs;
    } frames[AURORA_DECODE_LATENCY_FRAMES];
    unsigned head;
    unsigned count;
    uint64_t sumUs;
    unsigned decoded;
    /** Of the frame that came out last. */
    uint32_t lastUs;
    unsigned unmatched;
} AuroraDecodeLatency;

void AuroraDecodeLatencyReset(AuroraDecodeLatency *self);

void AuroraDecodeLatencyFed(AuroraDecodeLatency *self, uint64_t ptsMs, uint64_t nowUs);

/**
 * `pts` as the player carries it: the fed number itself, or the same in nanoseconds.
 * Frames fed before the one that came out are forgotten: the decoder dropped them.
 */
bool AuroraDecodeLatencyDecoded(AuroraDecodeLatency *self, uint64_t pts, uint64_t nowUs);

/** Average of the frames decoded since the last call; false when there were none. */
bool AuroraDecodeLatencyTake(AuroraDecodeLatency *self, uint32_t *averageUs);
