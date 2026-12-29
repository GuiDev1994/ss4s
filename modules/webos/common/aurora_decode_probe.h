#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aurora_decode_backlog.h"
#include "aurora_decode_stall.h"
#include "ss4s/modapi.h"

/**
 * Times LG's hardware decoder. NDL builds its GStreamer pipeline inside our process, so a probe on
 * the decoder's output pad sees every decoded frame. It only watches: nothing in the pipeline changes.
 * On a TV where the decoder cannot be found there is simply no measurement.
 */

/** Call right before the player loads, so the decoder is caught as it is added. */
void AuroraDecodeProbeBegin(SS4S_LoggingFunction *log);

/** Call before the player unloads. */
void AuroraDecodeProbeEnd(void);

/** Whether the next frame should go in, see AuroraDecodeBacklogNext. Always FEED without a measurement. */
AuroraBacklogAction AuroraDecodeProbeNext(void);

/**
 * Whether the decoder stopped giving pictures, see AuroraDecodeStallNext. Call before AuroraDecodeProbeNext.
 * After KEYFRAME or RELOAD the frame at hand must not be fed.
 */
AuroraStallAction AuroraDecodeProbeStalled(void);

/** Call right before handing the frame to the player. */
void AuroraDecodeProbeFed(uint64_t ptsMs);

/** Average time from feed to decoded picture since the last call; false when nothing came out. */
bool AuroraDecodeProbeTake(uint32_t *averageUs);
