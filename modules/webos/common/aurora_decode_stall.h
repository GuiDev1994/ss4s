#pragma once

#include <stdbool.h>
#include <stdint.h>

/**
 * Notices a decoder that stopped for good while the player keeps accepting frames.
 *
 * LG's AV1 decoder did that on a C5: the TV's firmware reset it by itself ("syntop_reset: reset vdec2 done"), no
 * picture came out any more, the sound went on and no NDL call reported an error. First the host is asked for a whole
 * picture; if that does not wake the decoder either, the player has to be loaded again.
 * No locking and no clock of its own: the caller provides both.
 */
/** Both must be exceeded, so that a host that sent nothing for a while is not taken for a dead decoder. */
#define AURORA_STALL_FRAMES 12
#define AURORA_STALL_KEYFRAME_US 300000ULL
/** From the request, and with frames fed since then. */
#define AURORA_STALL_RELOAD_US 700000ULL
#define AURORA_STALL_RELOAD_FRAMES 3
/** A player loaded again has this long for its first picture. */
#define AURORA_STALL_RETRY_US 3000000ULL
#define AURORA_STALL_MAX_RELOADS 3

typedef enum AuroraStallAction {
    AURORA_STALL_NONE,
    AURORA_STALL_KEYFRAME,
    AURORA_STALL_RELOAD,
} AuroraStallAction;

typedef struct AuroraDecodeStall {
    /** Something came out since the player was loaded. */
    bool producing;
    bool asked;
    /** Frames inside the decoder since `sinceUs`, when the last one came out. */
    unsigned inside;
    uint64_t sinceUs;
    uint64_t askedUs;
    unsigned askedInside;
    /** In a row, without a picture in between. */
    unsigned reloads;
} AuroraDecodeStall;

/** The player is about to load. After AURORA_STALL_RELOAD the reload count is kept. */
void AuroraDecodeStallLoaded(AuroraDecodeStall *self, bool recovering);

void AuroraDecodeStallFed(AuroraDecodeStall *self, uint64_t nowUs);

/** A frame came out, with `waiting` still inside. */
void AuroraDecodeStallDecoded(AuroraDecodeStall *self, unsigned waiting, uint64_t nowUs);

/** Before each feed. */
AuroraStallAction AuroraDecodeStallNext(AuroraDecodeStall *self, uint64_t nowUs);
