#include "aurora_decode_probe.h"

#include "aurora_decode_latency.h"
#include "aurora_player_setup.h"

#include <dlfcn.h>
#include <pthread.h>
#include <string.h>
#include <time.h>

#include <glib-object.h>

/** Frames that may come out without a match before the log says so. */
#define UNMATCHED_LOG_AT 120
/** At most one line about cut queues in this time. */
#define SKIP_LOG_US 5000000ULL

#define PAD_PROBE_TYPE_BUFFER (1 << 4)
#define PAD_PROBE_OK 1

/* 32-bit layouts of GstPadProbeInfo and the start of GstBuffer, so the build needs no GStreamer
 * headers. A wrong guess only means no timestamp ever matches a fed one. */
typedef struct ProbeInfo {
    guint type;
    gulong id;
    void *data;
} ProbeInfo;

typedef struct ProbeBuffer {
    gsize type;
    gint refcount;
    gint lockstate;
    guint flags;
    void *functions[3];
    guint privUint;
    void *privPointer;
    void *pool;
    guint64 pts;
} ProbeBuffer;

typedef int (*ProbeCallback)(void *pad, ProbeInfo *info, gpointer data);

static pthread_mutex_t probeLock = PTHREAD_MUTEX_INITIALIZER;
static AuroraDecodeLatency probeLatency;
static AuroraDecodeBacklog probeBacklog;
static AuroraDecodeStall probeStall;
static bool probeReloading;
/** For the log: what the stream went through before the decoder stopped. */
static uint64_t probeCutUs;
static SS4S_LoggingFunction *probeLog;
static bool probeActive;
static bool probeAttached;
static bool probeHooked;
static bool probeMatchLogged;
static bool probeMissLogged;
static unsigned probeSkipsLogged;
static uint64_t probeSkipLogUs;

static void *(*getStaticPad)(void *, const char *);
static gulong (*addProbe)(void *, int, ProbeCallback, gpointer, GDestroyNotify);

static uint64_t NowUs(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t) now.tv_sec * 1000000ULL + (uint64_t) now.tv_nsec / 1000ULL;
}

/** Once per decoded frame, on the decoder's output thread. */
static int FrameDecoded(void *pad, ProbeInfo *info, gpointer data) {
    (void) pad;
    (void) data;
    const uint64_t now = NowUs();
    const ProbeBuffer *buffer = info->data;
    if (buffer == NULL) {
        return PAD_PROBE_OK;
    }
    const uint64_t pts = buffer->pts;
    SS4S_LoggingFunction *log = NULL;
    bool matched = false;
    pthread_mutex_lock(&probeLock);
    const bool active = probeActive;
    if (active) {
        matched = AuroraDecodeLatencyDecoded(&probeLatency, pts, now);
        AuroraDecodeStallDecoded(&probeStall, probeLatency.count, now);
        if (matched) {
            AuroraDecodeBacklogDecoded(&probeBacklog, probeLatency.count, probeLatency.lastUs, now);
        }
        if (matched && !probeMatchLogged) {
            probeMatchLogged = true;
            log = probeLog;
        } else if (!matched && !probeMissLogged && !probeMatchLogged &&
                   probeLatency.unmatched >= UNMATCHED_LOG_AT) {
            probeMissLogged = true;
            log = probeLog;
        }
    }
    pthread_mutex_unlock(&probeLock);
    if (active) {
        AuroraPlayerSetupFrame(info->data);
    }
    if (log != NULL) {
        log(SS4S_LogLevelInfo, "Decode", "%s, pts=%llu",
            matched ? "Timing the decoder" : "Decoder timestamps do not match the fed ones, no decode time",
            (unsigned long long) pts);
    }
    return PAD_PROBE_OK;
}

static bool IsVideoDecoder(GObject *object) {
    gchar *name = g_ascii_strdown(G_OBJECT_TYPE_NAME(object), -1);
    const bool result = strstr(name, "videodec") != NULL && strstr(name, "bin") == NULL;
    g_free(name);
    return result;
}

/** Runs for every element added to any GstBin of the process, on the thread that adds it. */
static gboolean ElementAdded(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer data) {
    (void) hint;
    (void) data;
    GObject *object = count >= 2 ? g_value_get_object(&values[1]) : NULL;
    if (object == NULL) {
        return TRUE;
    }
    pthread_mutex_lock(&probeLock);
    const bool active = probeActive;
    SS4S_LoggingFunction *setupLog = probeLog;
    pthread_mutex_unlock(&probeLock);
    if (active) {
        AuroraPlayerSetupElement(object, setupLog);
    }
    if (!IsVideoDecoder(object)) {
        return TRUE;
    }
    pthread_mutex_lock(&probeLock);
    const bool attach = probeActive && !probeAttached;
    probeAttached |= attach;
    SS4S_LoggingFunction *log = probeLog;
    pthread_mutex_unlock(&probeLock);
    if (!attach) {
        return TRUE;
    }
    /* Outside the lock: these take the element's own locks. The probe goes away with the pad. */
    void *pad = getStaticPad(object, "src");
    const bool ok = pad != NULL && addProbe(pad, PAD_PROBE_TYPE_BUFFER, FrameDecoded, NULL, NULL) != 0;
    if (pad != NULL) {
        g_object_unref(pad);
    }
    if (log != NULL) {
        log(SS4S_LogLevelInfo, "Decode", "%s: %s", G_OBJECT_TYPE_NAME(object),
            ok ? "watching its output" : "no output pad to watch");
    }
    return TRUE;
}

/** The signal exists only once GStreamer is up; LG's player starts it with this same call. */
static const char *InstallHook(void) {
    void *gst = dlopen("libgstreamer-1.0.so.0", RTLD_NOW);
    void *cool = dlopen("libgstcool-1.0.so.0", RTLD_NOW);
    if (gst == NULL || cool == NULL) {
        return "GStreamer not found";
    }
    GType (*binType)(void) = (GType (*)(void)) dlsym(gst, "gst_bin_get_type");
    gboolean (*init)(int *, char ***, GError **) =
            (gboolean (*)(int *, char ***, GError **)) dlsym(cool, "gst_cool_init_check");
    getStaticPad = (void *(*)(void *, const char *)) dlsym(gst, "gst_element_get_static_pad");
    addProbe = (gulong (*)(void *, int, ProbeCallback, gpointer, GDestroyNotify)) dlsym(gst, "gst_pad_add_probe");
    if (binType == NULL || init == NULL || getStaticPad == NULL || addProbe == NULL) {
        return "GStreamer lacks a function";
    }
    if (!init(NULL, NULL, NULL)) {
        return "GStreamer did not start";
    }
    g_type_class_ref(binType());
    const guint signal = g_signal_lookup("element-added", binType());
    if (signal == 0) {
        return "GstBin has no element-added signal";
    }
    /* The hook stays for the life of the process, so this module must never be unmapped. */
    Dl_info self;
    if (dladdr((void *) &probeLock, &self) == 0 ||
        dlopen(self.dli_fname, RTLD_NOW | RTLD_NODELETE) == NULL) {
        return "module cannot stay loaded";
    }
    probeHooked = g_signal_add_emission_hook(signal, 0, ElementAdded, NULL, NULL) != 0;
    return probeHooked ? NULL : "hook refused";
}

void AuroraDecodeProbeBegin(SS4S_LoggingFunction *log) {
    if (!probeHooked) {
        const char *error = InstallHook();
        if (error != NULL) {
            log(SS4S_LogLevelInfo, "Decode", "No decode time: %s", error);
            return;
        }
    }
    pthread_mutex_lock(&probeLock);
    AuroraDecodeLatencyReset(&probeLatency);
    AuroraDecodeBacklogReset(&probeBacklog);
    AuroraDecodeStallLoaded(&probeStall, probeReloading);
    probeReloading = false;
    probeCutUs = 0;
    probeLog = log;
    probeAttached = false;
    probeMatchLogged = false;
    probeMissLogged = false;
    probeSkipsLogged = 0;
    probeActive = true;
    pthread_mutex_unlock(&probeLock);
}

void AuroraDecodeProbeEnd(void) {
    pthread_mutex_lock(&probeLock);
    probeActive = false;
    pthread_mutex_unlock(&probeLock);
}

AuroraStallAction AuroraDecodeProbeStalled(void) {
    const uint64_t now = NowUs();
    AuroraStallAction action = AURORA_STALL_NONE;
    pthread_mutex_lock(&probeLock);
    if (probeActive && probeAttached) {
        action = AuroraDecodeStallNext(&probeStall, now);
        if (action != AURORA_STALL_NONE) {
            /* What comes next is a whole picture, nothing left to hold back for. */
            AuroraDecodeBacklogReset(&probeBacklog);
            probeSkipsLogged = 0;
            probeReloading = action == AURORA_STALL_RELOAD;
        }
    }
    SS4S_LoggingFunction *log = probeLog;
    const unsigned inside = probeStall.inside;
    const unsigned silentMs = (unsigned) ((now - probeStall.sinceUs) / 1000);
    const int cutMs = probeCutUs != 0 ? (int) ((now - probeCutUs) / 1000) : -1;
    pthread_mutex_unlock(&probeLock);
    if (action != AURORA_STALL_NONE) {
        log(SS4S_LogLevelWarn, "Decode", "Decoder stopped: no picture for %u ms, %u frames inside, last queue cut "
                                         "%d ms ago. %s", silentMs, inside, cutMs,
            action == AURORA_STALL_RELOAD ? "Loading the player again" : "Asking for a whole picture");
    }
    return action;
}

AuroraBacklogAction AuroraDecodeProbeNext(void) {
    const uint64_t now = NowUs();
    AuroraBacklogAction action = AURORA_BACKLOG_FEED;
    unsigned skips = 0;
    pthread_mutex_lock(&probeLock);
    if (probeActive && probeAttached) {
        action = AuroraDecodeBacklogNext(&probeBacklog, probeLatency.count, now);
        if (action == AURORA_BACKLOG_RESUME) {
            probeCutUs = now;
        }
        /* A scene that is too heavy cuts the queue several times a second. */
        if (probeBacklog.skips != probeSkipsLogged && now - probeSkipLogUs >= SKIP_LOG_US) {
            skips = probeBacklog.skips - probeSkipsLogged;
            probeSkipsLogged = probeBacklog.skips;
            probeSkipLogUs = now;
        }
    }
    SS4S_LoggingFunction *log = probeLog;
    const unsigned waiting = probeBacklog.waiting;
    const uint32_t delayMs = probeBacklog.delayUs / 1000;
    pthread_mutex_unlock(&probeLock);
    if (skips > 0) {
        log(SS4S_LogLevelInfo, "Decode", "Decoder too slow for this scene: queue cut %u times, last at %u frames, %u ms",
            skips, waiting, (unsigned) delayMs);
    }
    return action;
}

void AuroraDecodeProbeFed(uint64_t ptsMs) {
    const uint64_t now = NowUs();
    pthread_mutex_lock(&probeLock);
    if (probeActive && probeAttached) {
        AuroraDecodeLatencyFed(&probeLatency, ptsMs, now);
        AuroraDecodeStallFed(&probeStall, now);
    }
    pthread_mutex_unlock(&probeLock);
}

bool AuroraDecodeProbeTake(uint32_t *averageUs) {
    pthread_mutex_lock(&probeLock);
    const bool result = probeActive && AuroraDecodeLatencyTake(&probeLatency, averageUs);
    pthread_mutex_unlock(&probeLock);
    return result;
}
