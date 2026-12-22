#include <stddef.h>
#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#include "ndl_common.h"
#include "opus_empty.h"
#include "opus_fix.h"

static bool IsOpusPassthroughSupported(const OpusConfig *config);

static bool ParseOpusConfig(const unsigned char *codecData, size_t codecDataLen, OpusConfig *config);

static int SupportsPCM6Channel = 0;

static int DriverInit(int argc, char *argv[]) {
    (void) argc;
    (void) argv;
    /*
     * webOS 7.0 introduced PCM 6-channel support as well as NDL_DirectAudioRegisterCallback.
     * We can use this to determine if the platform supports 6-channel PCM. 
     */
    SupportsPCM6Channel = dlsym(RTLD_DEFAULT, "NDL_DirectAudioRegisterCallback") != 0;
    return 0;
}

static bool GetCapabilities(SS4S_AudioCapabilities *capabilities, SS4S_AudioCodec wantedCodecs) {
    enum SS4S_AudioCodec opusCodec = SS4S_AUDIO_OPUS;
    SS4S_AudioCodec matchedCodecs = wantedCodecs & (SS4S_AUDIO_PCM_S16LE | opusCodec);
    if (matchedCodecs == 0) {
        return false;
    }
    capabilities->codecs = SS4S_AUDIO_PCM_S16LE | opusCodec;
    /*
     * Don't check for system settings to determine the number of channels, just provide 6 channels.
     * webOS should be able to down-mix that anyway.
     */
    capabilities->maxChannels = 6;
    return true;
}

static SS4S_AudioCodec GetPreferredCodecs(const SS4S_AudioInfo *info) {
    if (info->numOfChannels == 6) {
        return SS4S_AUDIO_OPUS;
    }
    return SS4S_AUDIO_PCM_S16LE;
}

static SS4S_AudioOpenResult OpenAudio(const SS4S_AudioInfo *info, SS4S_AudioInstance **instance,
                                      SS4S_PlayerContext *context) {
    SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL", "OpenAudio called");
    pthread_mutex_lock(&SS4S_NDL_webOS5_Lock);
    context->audioPlcFrames = 0;
    context->audioWinFeeds = 0;
    context->audioWinRepeats = 0;
    context->audioWinMaxGapMs = 0;
    context->audioLastFeedMs = 0;
    SS4S_AudioOpenResult result;
    switch (info->codec) {
        case SS4S_AUDIO_PCM_S16LE: {
            const char *mode = "stereo";
            if (info->numOfChannels == 1) {
                mode = "mono";
            } else if (info->numOfChannels == 6) {
                if (SupportsPCM6Channel) {
                    mode = "6-channel";
                } else {
                    SS4S_NDL_webOS5_Log(SS4S_LogLevelWarn, "NDL", "6-channel PCM is not supported, "
                                                                  "falling back to stereo");
                }
            }
            NDL_DIRECTAUDIO_PCM_INFO_T pcmInfo = {
                    .type = NDL_AUDIO_TYPE_PCM,
                    .format = NDL_DIRECTMEDIA_AUDIO_PCM_FORMAT_S16LE,
                    .channelMode = mode,
                    .sampleRate = NDL_DIRECTMEDIA_AUDIO_PCM_SAMPLE_RATE_OF(info->sampleRate),
            };
            context->mediaInfo.audio.pcm = pcmInfo;
            break;
        }
        case SS4S_AUDIO_OPUS: {
            NDL_DIRECTMEDIA_AUDIO_OPUS_INFO_T opusInfo = {
                    .type = NDL_AUDIO_TYPE_OPUS,
                    .channels = info->numOfChannels,
                    .sampleRate = info->sampleRate / 1000.0,
            };
            if (info->codecData && info->codecDataLen) {
                OpusConfig opusConfig;
                if (!ParseOpusConfig(info->codecData, info->codecDataLen, &opusConfig)) {
                    result = SS4S_AUDIO_OPEN_UNSUPPORTED_CODEC;
                    goto finish;
                }
                /*
                 * Empty-frame helper is the LOADCOMPLETED prime only. A steady-state
                 * metronome (silence packets after the prime) is what punktfunk
                 * removed and what made 5.1 cut: those packets raced real Opus
                 * frames and the feed path dropped the real ones.
                 */
                uint32_t samplesPerFrame = info->samplesPerFrame ? info->samplesPerFrame : 240;
                uint32_t frameDurationUs = 1000000u /
                                           (opusConfig.sampleRate / samplesPerFrame);
                context->opusEmpty = SS4S_OpusEmptyCreate(opusConfig.channels, opusConfig.streamCount,
                                                          opusConfig.coupledCount, frameDurationUs);
                if (!context->opusEmpty) {
                    result = SS4S_AUDIO_OPEN_ERROR;
                    goto finish;
                }
                if (opusConfig.channels == 6) {
                    SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL",
                                        "Opus 5.1 streams=%d coupled=%d mapping=[%u,%u,%u,%u,%u,%u] "
                                        "frame=%uus",
                                        opusConfig.streamCount, opusConfig.coupledCount,
                                        opusConfig.mapping[0], opusConfig.mapping[1], opusConfig.mapping[2],
                                        opusConfig.mapping[3], opusConfig.mapping[4], opusConfig.mapping[5],
                                        (unsigned) frameDurationUs);
                }
                /* Aurora "Re-encode 5.1 audio" (SS4S_NDL_OPUS_REENCODE=1): transcode even a layout
                 * NDL could take as is. Passthrough cut out on the C5 (#80); the transcoder's CBR
                 * output in NDL's own 4-stream layout did not when it was last tried. */
                const char *reencodeEnv = getenv("SS4S_NDL_OPUS_REENCODE");
                const bool forceReencode = reencodeEnv != NULL && strcmp(reencodeEnv, "1") == 0;
                if (opusConfig.channels == 6 && (forceReencode || !IsOpusPassthroughSupported(&opusConfig))) {
                    SS4S_NDL_webOS5_Log(SS4S_LogLevelWarn, "NDL", "%s, enabling re-encoding. "
                                        "This will introduce audio latency",
                                        forceReencode ? "Re-encode 5.1 is on" : "Channel config is not supported");
                    context->opusFix = SS4S_NDLOpusFixCreate(&opusConfig);
                    if (!context->opusFix) {
                        result = SS4S_AUDIO_OPEN_ERROR;
                        goto finish;
                    }
                } else if (opusConfig.channels == 6) {
                    SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL", "Opus 5.1 passthrough (no re-encode)");
                }
            }
            context->mediaInfo.audio.opus = opusInfo;
            break;
        }
        default: {
            result = SS4S_AUDIO_OPEN_UNSUPPORTED_CODEC;
            goto finish;
        }
    }
    if (SS4S_NDL_webOS5_ReloadMedia(context) != 0) {
        result = SS4S_AUDIO_OPEN_ERROR;
        goto finish;
    }
    *instance = (SS4S_AudioInstance *) context;
    result = SS4S_AUDIO_OPEN_OK;

    finish:
    pthread_mutex_unlock(&SS4S_NDL_webOS5_Lock);
    SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL", "OpenAudio returned %d", result);
    return result;
}

typedef struct {
    int64_t pts;
} PlcStamp;

static int PlayPlcSilence(void *arg, const unsigned char *data, size_t size) {
    const PlcStamp *stamp = arg;
    return NDL_DirectAudioPlay((void *) data, size, (long long) stamp->pts);
}

static SS4S_AudioFeedResult FeedAudio(SS4S_AudioInstance *instance, const unsigned char *data, size_t size) {
    SS4S_PlayerContext *context = (void *) instance;
    if (!context->mediaLoaded) {
        return SS4S_AUDIO_FEED_NOT_READY;
    }
    /*
     * Limelight signals a lost packet with (NULL, 0) so the decoder can conceal it. Opus is
     * passed through to NDL undecoded, so there is no PLC here: feeding NULL fails and leaves
     * a hole in the plane. Substitute one silent frame of the same layout instead, stamped
     * like a real packet, so the timeline keeps moving.
     */
    const bool lost = data == NULL || size == 0;
    if (lost && context->opusEmpty == NULL) {
        return SS4S_AUDIO_FEED_OK;
    }
    if (!lost && context->opusFix) {
        int fixedSize = SS4S_NDLOpusFixProcess(context->opusFix, data, size);
        if (fixedSize < 0) {
            SS4S_NDL_webOS5_Log(SS4S_LogLevelWarn, "NDL", "SS4S_NDLOpusFixProcess returned %d", fixedSize);
            return SS4S_AUDIO_FEED_ERROR;
        }
        data = SS4S_NDLOpusFixGetBuffer(context->opusFix);
        size = fixedSize;
    }
    pthread_mutex_lock(&SS4S_NDL_webOS5_Lock);
    if (!context->mediaLoaded) {
        pthread_mutex_unlock(&SS4S_NDL_webOS5_Lock);
        return SS4S_AUDIO_FEED_NOT_READY;
    }
    /*
     * Stamp on the player clock and never step below the last stamp: a rewind under the
     * prime mutes the plane. Same rule as punktfunk's NDL plane (lead 0). A fixed lead,
     * sequential per-frame stamps with shedding, and pts 0 were tried against the C5 5.1
     * cuts in 2026-12 and none of them stopped them.
     */
    int64_t now_ms = (int64_t) SS4S_NDL_webOS5_GetPts(context);
    if (now_ms < 0) {
        now_ms = 0;
    }
    int64_t pts = context->lastAudioPtsMs > now_ms ? context->lastAudioPtsMs : now_ms;
    if (pts == context->lastAudioPtsMs) {
        context->audioWinRepeats++;
    }
    if (context->audioLastFeedMs > 0 && now_ms - context->audioLastFeedMs > context->audioWinMaxGapMs) {
        context->audioWinMaxGapMs = now_ms - context->audioLastFeedMs;
    }
    context->audioLastFeedMs = now_ms;
    context->audioWinFeeds++;
    context->lastAudioPtsMs = pts;
    int rc;
    if (lost) {
        PlcStamp stamp = {.pts = pts};
        rc = SS4S_OpusEmptyFeed(context->opusEmpty, PlayPlcSilence, &stamp);
        context->audioPlcFrames++;
    } else {
        rc = NDL_DirectAudioPlay((void *) data, size, (long long) pts);
    }
    if (rc != 0) {
        SS4S_NDL_webOS5_Log(SS4S_LogLevelWarn, "NDL", "NDL_DirectAudioPlay%s returned %d: %s",
                            lost ? " (PLC silence)" : "", rc, NDL_DirectMediaGetError());
        pthread_mutex_unlock(&SS4S_NDL_webOS5_Lock);
        return SS4S_AUDIO_FEED_ERROR;
    }
    /* Snapshot the 1 s window under the lock, log after releasing it. */
    bool logWindow = now_ms - context->lastAudioFillLogMs >= 1000;
    unsigned winFeeds = 0, winRepeats = 0, plcFrames = 0;
    long long winMaxGap = 0;
    if (logWindow) {
        context->lastAudioFillLogMs = now_ms;
        winFeeds = context->audioWinFeeds;
        winRepeats = context->audioWinRepeats;
        winMaxGap = (long long) context->audioWinMaxGapMs;
        plcFrames = context->audioPlcFrames;
        context->audioWinFeeds = 0;
        context->audioWinRepeats = 0;
        context->audioWinMaxGapMs = 0;
    }
    pthread_mutex_unlock(&SS4S_NDL_webOS5_Lock);
    if (logWindow) {
        /* 5 ms Opus frames: ~200 feeds/s. Repeats = packets stamped on the previous stamp. */
        SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL",
                            "Audio feed 1s: %u packets, %u repeated stamps, max gap %lld ms, PLC %u",
                            winFeeds, winRepeats, winMaxGap, plcFrames);
    }
    return SS4S_AUDIO_FEED_OK;
}

static void CloseAudio(SS4S_AudioInstance *instance) {
    SS4S_NDL_webOS5_Log(SS4S_LogLevelInfo, "NDL", "CloseAudio called");
    pthread_mutex_lock(&SS4S_NDL_webOS5_Lock);
    SS4S_PlayerContext *context = (void *) instance;
    context->mediaInfo.audio.type = 0;
    if (context->opusFix) {
        SS4S_NDLOpusFixDestroy(context->opusFix);
        context->opusFix = NULL;
    }
    /* Join the gap-filler outside the driver lock — its feed callback takes it. */
    SS4S_OpusEmpty *empty = context->opusEmpty;
    context->opusEmpty = NULL;
    SS4S_NDL_webOS5_UnloadMedia(context);
    pthread_mutex_unlock(&SS4S_NDL_webOS5_Lock);
    SS4S_OpusEmptyDestroy(empty);
}


bool IsOpusPassthroughSupported(const OpusConfig *config) {
    static const uint8_t wantedMapping[6] = {0, 1, 4, 5, 2, 3};
    return config->streamCount == 4 && config->coupledCount == 2 && memcmp(config->mapping, wantedMapping, 6) == 0;
}

bool ParseOpusConfig(const unsigned char *codecData, size_t codecDataLen, OpusConfig *config) {
    if (codecDataLen < 20 || memcmp(codecData, "OpusHead", 8) != 0) {
        return false;
    }
    memcpy(&config->sampleRate, codecData + 12, 4);
    config->channels = codecData[9];
    config->streamCount = codecData[19];
    config->coupledCount = codecData[20];
    if (config->channels > sizeof(config->mapping)) {
        // We can only represent up to sizeof(mapping) channels (5.1 layout).
        // Anything wider (e.g. 7.1 surround = 8 channels) would overflow the
        // fixed-size mapping array on the memcpy below.
        return false;
    }
    if ((int) codecDataLen >= 21 + config->channels) {
        memcpy(config->mapping, codecData + 21, config->channels);
    } else {
        config->mapping[0] = 0;
        config->mapping[1] = 0;
    }
    return true;
}

const SS4S_AudioDriver SS4S_NDL_webOS5_AudioDriver = {
        .Base = {
                .Init = DriverInit,
                .PostInit = SS4S_NDL_webOS5_Driver_PostInit,
                .Quit = SS4S_NDL_webOS5_Driver_Quit,
        },
        .GetCapabilities = GetCapabilities,
        .GetPreferredCodecs = GetPreferredCodecs,
        .Open = OpenAudio,
        .Feed = FeedAudio,
        .Close = CloseAudio,
};