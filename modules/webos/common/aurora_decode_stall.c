#include "aurora_decode_stall.h"

#include <string.h>

void AuroraDecodeStallLoaded(AuroraDecodeStall *self, bool recovering) {
    const unsigned reloads = recovering ? self->reloads : 0;
    memset(self, 0, sizeof(*self));
    self->reloads = reloads;
}

void AuroraDecodeStallFed(AuroraDecodeStall *self, uint64_t nowUs) {
    if (self->inside++ == 0) {
        self->sinceUs = nowUs;
    }
}

void AuroraDecodeStallDecoded(AuroraDecodeStall *self, unsigned waiting, uint64_t nowUs) {
    self->producing = true;
    self->asked = false;
    self->reloads = 0;
    self->inside = waiting;
    self->sinceUs = nowUs;
}

static AuroraStallAction Reload(AuroraDecodeStall *self) {
    self->reloads++;
    return AURORA_STALL_RELOAD;
}

AuroraStallAction AuroraDecodeStallNext(AuroraDecodeStall *self, uint64_t nowUs) {
    if (self->inside < AURORA_STALL_FRAMES) {
        return AURORA_STALL_NONE;
    }
    if (!self->producing) {
        /* A first load that shows nothing may just be a TV where the output cannot be seen. */
        const bool retry = self->reloads > 0 && self->reloads < AURORA_STALL_MAX_RELOADS;
        return retry && nowUs - self->sinceUs >= AURORA_STALL_RETRY_US ? Reload(self) : AURORA_STALL_NONE;
    }
    if (!self->asked) {
        if (nowUs - self->sinceUs < AURORA_STALL_KEYFRAME_US) {
            return AURORA_STALL_NONE;
        }
        self->asked = true;
        self->askedUs = nowUs;
        self->askedInside = self->inside;
        return AURORA_STALL_KEYFRAME;
    }
    if (nowUs - self->askedUs < AURORA_STALL_RELOAD_US ||
        self->inside < self->askedInside + AURORA_STALL_RELOAD_FRAMES) {
        return AURORA_STALL_NONE;
    }
    return Reload(self);
}
