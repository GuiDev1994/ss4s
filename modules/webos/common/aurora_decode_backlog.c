#include "aurora_decode_backlog.h"

#include <string.h>

static void StartWindow(AuroraDecodeBacklog *self, uint64_t nowUs) {
    self->windowStartUs = nowUs;
    self->samples = 0;
}

void AuroraDecodeBacklogReset(AuroraDecodeBacklog *self) {
    memset(self, 0, sizeof(*self));
}

void AuroraDecodeBacklogDecoded(AuroraDecodeBacklog *self, unsigned waiting, uint32_t delayUs, uint64_t nowUs) {
    if (self->skipping) {
        return;
    }
    if (self->samples == 0) {
        self->windowStartUs = nowUs;
        self->minWaiting = waiting;
        self->minDelayUs = delayUs;
    }
    self->samples++;
    if (waiting < self->minWaiting) {
        self->minWaiting = waiting;
    }
    if (delayUs < self->minDelayUs) {
        self->minDelayUs = delayUs;
    }
    if (nowUs - self->windowStartUs < AURORA_BACKLOG_WINDOW_US) {
        return;
    }
    self->waiting = self->minWaiting;
    self->delayUs = self->minDelayUs;
    if (!self->hasBest) {
        self->hasBest = true;
        self->bestWaiting = self->waiting;
        self->bestDelayUs = self->delayUs;
    }
    if (self->waiting < self->bestWaiting) {
        self->bestWaiting = self->waiting;
    }
    if (self->delayUs < self->bestDelayUs) {
        self->bestDelayUs = self->delayUs;
    }
    self->standing = self->waiting >= self->bestWaiting + AURORA_BACKLOG_FRAMES &&
                     self->delayUs >= self->bestDelayUs + AURORA_BACKLOG_DELAY_US;
    StartWindow(self, nowUs);
}

AuroraBacklogAction AuroraDecodeBacklogNext(AuroraDecodeBacklog *self, unsigned waiting, uint64_t nowUs) {
    if (!self->skipping) {
        if (!self->standing) {
            return AURORA_BACKLOG_FEED;
        }
        self->skipping = true;
        self->skipStartUs = nowUs;
        self->skips++;
    }
    if (waiting > self->bestWaiting + AURORA_BACKLOG_RESUME_FRAMES &&
        nowUs - self->skipStartUs < AURORA_BACKLOG_DRAIN_US) {
        return AURORA_BACKLOG_HOLD;
    }
    self->skipping = false;
    self->standing = false;
    self->samples = 0;
    return AURORA_BACKLOG_RESUME;
}
