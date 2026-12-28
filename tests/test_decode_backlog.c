#include "../modules/webos/common/aurora_decode_backlog.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* A decoder with its own rate behind an unlimited queue, fed at 120 fps. */
typedef struct Sim {
    AuroraDecodeBacklog backlog;
    uint64_t now;
    uint64_t fed[8192];
    unsigned head, tail;
    uint64_t busyUntil;
    unsigned worst;
    uint64_t resumeAt;
    unsigned withheld;
    unsigned longestGap, gap;
    uint64_t delayMax;
} Sim;

static Sim sim;

static void Reset(void) {
    memset(&sim, 0, sizeof(sim));
    sim.now = 1000000;
    AuroraDecodeBacklogReset(&sim.backlog);
}

/* `held` frames never leave the decoder until newer ones push them out. */
static void Run(unsigned seconds, unsigned decodeUs, unsigned held) {
    sim.delayMax = 0;
    for (unsigned i = 0; i < seconds * 120; i++) {
        const uint64_t next = sim.now + 8333;
        while (sim.tail - sim.head > held) {
            const uint64_t fedUs = sim.fed[sim.head % 8192];
            const uint64_t start = sim.busyUntil > fedUs ? sim.busyUntil : fedUs;
            const uint64_t done = start + decodeUs;
            if (done > next) {
                break;
            }
            sim.busyUntil = done;
            sim.head++;
            const uint64_t out = held > 0 ? next : done;
            sim.delayMax = out - fedUs > sim.delayMax ? out - fedUs : sim.delayMax;
            AuroraDecodeBacklogDecoded(&sim.backlog, sim.tail - sim.head, (uint32_t) (out - fedUs), out);
        }
        sim.now = next;
        const unsigned waiting = sim.tail - sim.head;
        sim.worst = waiting > sim.worst ? waiting : sim.worst;
        /* Once asked, the host needs 20 ms to send a frame that does not depend on those withheld. */
        if (sim.now >= sim.resumeAt) {
            const AuroraBacklogAction action = AuroraDecodeBacklogNext(&sim.backlog, waiting, sim.now);
            if (action == AURORA_BACKLOG_FEED) {
                sim.fed[sim.tail++ % 8192] = sim.now;
                sim.gap = 0;
                continue;
            }
            if (action == AURORA_BACKLOG_RESUME) {
                sim.resumeAt = sim.now + 20000;
            }
        }
        sim.withheld++;
        sim.gap++;
        sim.longestGap = sim.gap > sim.longestGap ? sim.gap : sim.longestGap;
    }
}

int main(void) {
    /* Keeps up: never touched. */
    Reset();
    Run(120, 7000, 0);
    assert(sim.backlog.skips == 0);

    /* Always holds six frames, as a slower TV may: not a backlog. */
    Reset();
    Run(120, 7000, 6);
    assert(sim.backlog.skips == 0);

    /* A stall of 50 ms that a fast decoder works off by itself. */
    Reset();
    Run(5, 5000, 0);
    sim.busyUntil = sim.now + 50000;
    Run(20, 5000, 0);
    assert(sim.backlog.skips == 0);

    /* A stall of 0.3 s with a decoder that has no speed to spare: cleared once, for good. */
    Reset();
    Run(5, 8300, 0);
    sim.busyUntil = sim.now + 300000;
    Run(60, 8300, 0);
    assert(sim.backlog.skips == 1);
    assert(sim.tail - sim.head <= 2);

    /* The C5 in a heavy AV1 scene: 105 of 120 fps. It used to reach half a second or more. */
    Reset();
    Run(5, 7000, 0);
    Run(120, 9524, 0);
    printf("105 fps: %u cuts in 120 s, %u withheld, longest gap %u, worst queue %u, worst delay %u ms\n", sim.backlog.skips,
           sim.withheld, sim.longestGap, sim.worst, (unsigned) (sim.delayMax / 1000));
    assert(sim.delayMax < 80000);
    assert(sim.longestGap <= 8);
    /* No more frames lost than the decoder could not take anyway, give or take. */
    assert(sim.withheld < 120 * 15 * 13 / 10);

    /* Back in a light scene nothing more is left out. */
    const unsigned cuts = sim.backlog.skips;
    Run(1, 7000, 0);
    const unsigned settled = sim.backlog.skips;
    assert(settled <= cuts + 1);
    Run(60, 7000, 0);
    assert(sim.backlog.skips == settled);

    /* A decoder that stopped gets frames again after a while. */
    Reset();
    sim.backlog.standing = true;
    assert(AuroraDecodeBacklogNext(&sim.backlog, 20, 1000) == AURORA_BACKLOG_HOLD);
    assert(AuroraDecodeBacklogNext(&sim.backlog, 20, 1400000) == AURORA_BACKLOG_HOLD);
    assert(AuroraDecodeBacklogNext(&sim.backlog, 20, 1502000) == AURORA_BACKLOG_RESUME);
    assert(AuroraDecodeBacklogNext(&sim.backlog, 20, 1510000) == AURORA_BACKLOG_FEED);
    return 0;
}
