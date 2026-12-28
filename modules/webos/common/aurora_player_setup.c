#include "aurora_player_setup.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RESOURCE_INFO "resource-info"

typedef void (*SetProperty)(GObject *object, guint id, const GValue *value, GParamSpec *spec);

/** What LG's decoder puts in a buffer in place of a picture. Offsets read from libgstlxvideodec and its sink. */
#define FRAME_INFO_SIZE 188
#define FRAME_INFO_RATE_OFFSET 32

#define MAP_READ 1

/** Start of GstMapInfo, with room for the rest. */
typedef struct MapInfo {
    void *memory;
    int flags;
    uint8_t *data;
    gsize size;
    void *rest[16];
} MapInfo;

typedef struct PatchedClass {
    GType type;
    SetProperty original;
} PatchedClass;

static pthread_mutex_t setupLock = PTHREAD_MUTEX_INITIALIZER;
static float wantedRate;
static int32_t wantedFraction[2];
static bool frameLogged;
static SS4S_LoggingFunction *setupLog;
/** Every kind of element that takes resources: video and audio, four in one player. Stays for the life of the process. */
static PatchedClass patched[16];
static unsigned patchedCount;
static void (*structureSet)(void *structure, const char *field, ...);
static gboolean (*bufferMap)(void *buffer, MapInfo *info, int flags);
static void (*bufferUnmap)(void *buffer, MapInfo *info);

static void SetPropertyWithRate(GObject *object, guint id, const GValue *value, GParamSpec *spec) {
    SetProperty original = NULL;
    pthread_mutex_lock(&setupLock);
    for (unsigned i = 0; i < patchedCount; i++) {
        if (patched[i].type == spec->owner_type) {
            original = patched[i].original;
        }
    }
    const float frameRate = wantedRate;
    SS4S_LoggingFunction *log = setupLog;
    pthread_mutex_unlock(&setupLock);
    if (original == NULL) {
        return;
    }
    if (frameRate <= 0 || g_strcmp0(spec->name, RESOURCE_INFO) != 0 || !G_VALUE_HOLDS_BOXED(value) ||
        g_value_get_boxed(value) == NULL) {
        original(object, id, value, spec);
        return;
    }
    GValue changed = G_VALUE_INIT;
    g_value_init(&changed, G_VALUE_TYPE(value));
    g_value_copy(value, &changed);
    structureSet(g_value_get_boxed(&changed), "hfr", G_TYPE_BOOLEAN, TRUE, "max-frame-rate", G_TYPE_FLOAT,
                 (double) frameRate, NULL);
    original(object, id, &changed, spec);
    g_value_unset(&changed);
    if (log != NULL) {
        log(SS4S_LogLevelInfo, "Player", "%s: asked for %.2f fps", G_OBJECT_TYPE_NAME(object), (double) frameRate);
    }
}

/** False when the class cannot be patched. */
static bool PatchClass(GType type) {
    if (structureSet == NULL) {
        void *gst = dlopen("libgstreamer-1.0.so.0", RTLD_NOW);
        structureSet = gst != NULL ? (void (*)(void *, const char *, ...)) dlsym(gst, "gst_structure_set") : NULL;
        if (structureSet == NULL) {
            return false;
        }
    }
    for (unsigned i = 0; i < patchedCount; i++) {
        if (patched[i].type == type) {
            return true;
        }
    }
    GObjectClass *class = g_type_class_peek(type);
    if (class == NULL || class->set_property == NULL || patchedCount == G_N_ELEMENTS(patched)) {
        return false;
    }
    patched[patchedCount].type = type;
    patched[patchedCount].original = class->set_property;
    patchedCount++;
    class->set_property = SetPropertyWithRate;
    return true;
}

void AuroraPlayerSetupSet(int numerator, int denominator) {
    pthread_mutex_lock(&setupLock);
    wantedRate = numerator > 0 && denominator > 0 ? (float) numerator / (float) denominator : 0;
    wantedFraction[0] = numerator;
    wantedFraction[1] = denominator;
    frameLogged = false;
    if (wantedRate > 0 && bufferMap == NULL) {
        void *gst = dlopen("libgstreamer-1.0.so.0", RTLD_NOW);
        if (gst != NULL) {
            bufferUnmap = (void (*)(void *, MapInfo *)) dlsym(gst, "gst_buffer_unmap");
            bufferMap = bufferUnmap != NULL
                        ? (gboolean (*)(void *, MapInfo *, int)) dlsym(gst, "gst_buffer_map") : NULL;
        }
    }
    pthread_mutex_unlock(&setupLock);
}

void AuroraPlayerSetupElement(GObject *element, SS4S_LoggingFunction *log) {
    bool ok = true;
    pthread_mutex_lock(&setupLock);
    setupLog = log;
    if (wantedRate > 0) {
        const GParamSpec *spec = g_object_class_find_property(G_OBJECT_GET_CLASS(element), RESOURCE_INFO);
        if (spec != NULL) {
            ok = PatchClass(spec->owner_type);
        }
    }
    pthread_mutex_unlock(&setupLock);
    if (!ok && log != NULL) {
        log(SS4S_LogLevelWarn, "Player", "%s: could not ask for the frame rate", G_OBJECT_TYPE_NAME(element));
    }
}

void AuroraPlayerSetupFrame(void *buffer) {
    SS4S_LoggingFunction *log = NULL;
    int32_t old[2] = {0, 0};
    int32_t rate[2];
    pthread_mutex_lock(&setupLock);
    const bool wanted = wantedRate > 0 && bufferMap != NULL;
    memcpy(rate, wantedFraction, sizeof(rate));
    pthread_mutex_unlock(&setupLock);
    MapInfo map;
    /* Mapped for reading: a write map is refused when someone else also holds the buffer. */
    if (!wanted || !bufferMap(buffer, &map, MAP_READ)) {
        return;
    }
    if (map.size == FRAME_INFO_SIZE) {
        memcpy(old, map.data + FRAME_INFO_RATE_OFFSET, sizeof(old));
        /* Anything else there means the layout is not the one known, or the decoder does know the rate. */
        if ((old[0] == 0 || old[0] == 60) && (old[1] == 0 || old[1] == 1)) {
            memcpy(map.data + FRAME_INFO_RATE_OFFSET, rate, sizeof(rate));
        }
    }
    const gsize size = map.size;
    bufferUnmap(buffer, &map);
    pthread_mutex_lock(&setupLock);
    if (!frameLogged) {
        frameLogged = true;
        log = setupLog;
    }
    pthread_mutex_unlock(&setupLock);
    if (log != NULL) {
        log(SS4S_LogLevelInfo, "Player", "Frame rate on the decoded frames: %d/%d, asked for %d/%d (%u bytes)",
            (int) old[0], (int) old[1], (int) rate[0], (int) rate[1], (unsigned) size);
    }
}
