#include "../modules/webos/common/aurora_decode_stall.h"

#undef NDEBUG
#include <assert.h>
#include <string.h>

static AuroraDecodeStall stall;
static uint64_t now;

/* Feeds at 120 fps until something is asked for. Returns how long that took. */
static uint64_t FeedUntil(AuroraStallAction wanted, unsigned maxFrames) {
    const uint64_t start = now;
    for (unsigned i = 0; i < maxFrames; i++) {
        now += 8333;
        const AuroraStallAction action = AuroraDecodeStallNext(&stall, now);
        if (action != AURORA_STALL_NONE) {
            assert(action == wanted);
            return now - start;
        }
        AuroraDecodeStallFed(&stall, now);
    }
    assert(wanted == AURORA_STALL_NONE);
    return 0;
}

static void Play(unsigned frames, unsigned waiting) {
    for (unsigned i = 0; i < frames; i++) {
        now += 8333;
        assert(AuroraDecodeStallNext(&stall, now) == AURORA_STALL_NONE);
        AuroraDecodeStallFed(&stall, now);
        AuroraDecodeStallDecoded(&stall, waiting, now + 5000);
    }
}

int main(void) {
    now = 1000000;
    /* Output never seen: not this one's business. */
    AuroraDecodeStallLoaded(&stall, false);
    FeedUntil(AURORA_STALL_NONE, 5000);

    /* Playing well, also with a long queue. */
    AuroraDecodeStallLoaded(&stall, false);
    Play(1000, 0);
    Play(1000, 100);

    /* The host sent nothing for 5 s, with a few frames still held by the decoder. */
    Play(10, 5);
    now += 5000000;
    Play(100, 5);

    /* Dies: whole picture first, and it helps. */
    uint64_t took = FeedUntil(AURORA_STALL_KEYFRAME, 1000);
    assert(took >= 290000 && took < 330000);
    now += 60000;
    Play(100, 0);

    /* Dies for good: loaded again, and that helps. */
    FeedUntil(AURORA_STALL_KEYFRAME, 1000);
    /* Nothing from the host yet, so nothing to judge. */
    now += 5000000;
    assert(AuroraDecodeStallNext(&stall, now) == AURORA_STALL_NONE);
    FeedUntil(AURORA_STALL_RELOAD, 10);
    AuroraDecodeStallLoaded(&stall, true);
    FeedUntil(AURORA_STALL_NONE, 100);
    Play(100, 0);
    assert(stall.reloads == 0);

    /* Dies while frames are being withheld: the ones inside are enough to notice. */
    AuroraDecodeStallDecoded(&stall, 30, now);
    now += 310000;
    assert(AuroraDecodeStallNext(&stall, now) == AURORA_STALL_KEYFRAME);

    /* Never comes back: a few tries, then left alone. */
    FeedUntil(AURORA_STALL_RELOAD, 1000);
    AuroraDecodeStallLoaded(&stall, true);
    took = FeedUntil(AURORA_STALL_RELOAD, 1000);
    assert(took >= 3000000);
    AuroraDecodeStallLoaded(&stall, true);
    FeedUntil(AURORA_STALL_RELOAD, 1000);
    AuroraDecodeStallLoaded(&stall, true);
    FeedUntil(AURORA_STALL_NONE, 5000);
    return 0;
}
