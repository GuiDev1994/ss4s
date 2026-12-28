#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Notices a decoder that fell behind and decides which frames to leave out.
 *
 * LG's player queues compressed frames ahead of the decoder without limit and without telling anyone:
 * each feed returns at once while the delay grows. Here a queue counts as standing when, for a tenth of a
 * second, no frame came out without others waiting behind it. A shorter burst clears itself and is left alone.
 * Frames are then withheld until the queue is nearly gone, and only then is the host asked, once, to continue from
 * the last one that went in. Asking at the first one made the answer arrive with the queue still there: it had to be
 * withheld too, the host fell back to a whole picture, and that one was heavy enough to start the next queue.
 * No locking and no clock of its own: the caller provides both.
 */
#define AURORA_BACKLOG_WINDOW_US 100000ULL
/** Both must be exceeded, over the best window of the stream: some TVs always hold a few frames. */
#define AURORA_BACKLOG_FRAMES 3
#define AURORA_BACKLOG_DELAY_US 25000U
/** This many over the best are still decoded while the host's answer is on its way. */
#define AURORA_BACKLOG_RESUME_FRAMES 2
/** Past this without the queue going down the decoder has other problems. */
#define AURORA_BACKLOG_DRAIN_US 1500000ULL

typedef enum AuroraBacklogAction {
    AURORA_BACKLOG_FEED,
    /** Withhold this frame, more will follow. */
    AURORA_BACKLOG_HOLD,
    /** Withhold this frame and ask the host for one that does not need any of those withheld. */
    AURORA_BACKLOG_RESUME,
} AuroraBacklogAction;

typedef struct AuroraDecodeBacklog {
    uint64_t windowStartUs;
    unsigned samples;
    unsigned minWaiting;
    uint32_t minDelayUs;
    bool hasBest;
    unsigned bestWaiting;
    uint32_t bestDelayUs;
    bool standing;
    /** Of the last full window, for the log. */
    unsigned waiting;
    uint32_t delayUs;
    bool skipping;
    uint64_t skipStartUs;
    /** Times the queue had to be cut since the stream began. */
    unsigned skips;
} AuroraDecodeBacklog;

void AuroraDecodeBacklogReset(AuroraDecodeBacklog *self);

/** A frame came out `delayUs` after it was fed, with `waiting` frames fed after it still inside. */
void AuroraDecodeBacklogDecoded(AuroraDecodeBacklog *self, unsigned waiting, uint32_t delayUs, uint64_t nowUs);

/** Before each feed, with the frames still inside the decoder. After RESUME, call again only for the frame asked for. */
AuroraBacklogAction AuroraDecodeBacklogNext(AuroraDecodeBacklog *self, unsigned waiting, uint64_t nowUs);
