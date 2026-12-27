#include "vfh_v4l2.h"

#include <errno.h>
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>

extern char **environ;

/* Loads the decoder modules and waits for their devices. Exits 1 when one of
 * the two did not appear; the other may still work, so its status is only
 * logged. */
#define VFH_XYLEM_VIDEO "/usr/sbin/xylem-video"

/* It gives up after 2 seconds itself. Past this, counted from its start, it is
 * stuck, and films play in software until it does return. */
#define VFH_PREPARE_LIMIT_MS 5000

static pthread_mutex_t vfh_prepare_mutex = PTHREAD_MUTEX_INITIALIZER;
static pid_t vfh_prepare_pid;
static int64_t vfh_prepare_started_ms;

static int64_t vfh_v4l2_now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

typedef struct {
    bool offered;
    bool refused;
} vfh_v4l2_state;

void vfh_v4l2_prepare(void) {
    pthread_mutex_lock(&vfh_prepare_mutex);
    if (vfh_prepare_pid <= 0 && access(VFH_XYLEM_VIDEO, X_OK) == 0) {
        char *const arguments[] = { VFH_XYLEM_VIDEO, "on", NULL };
        pid_t pid = 0;
        int error = posix_spawn(&pid, VFH_XYLEM_VIDEO, NULL, NULL, arguments, environ);
        if (error == 0) {
            vfh_prepare_pid = pid;
            vfh_prepare_started_ms = vfh_v4l2_now_ms();
        } else fprintf(stderr, "videofromhell: %s did not start (%d)\n", VFH_XYLEM_VIDEO, error);
    }
    pthread_mutex_unlock(&vfh_prepare_mutex);
}

/* False while the drivers are still loading after the limit. */
static bool vfh_v4l2_wait_prepared(void) {
    bool ready = true;
    pthread_mutex_lock(&vfh_prepare_mutex);
    while (vfh_prepare_pid > 0) {
        int status = 0;
        pid_t done = waitpid(vfh_prepare_pid, &status, WNOHANG);
        if (done < 0 && errno == EINTR) continue;
        if (done == 0) {
            if (vfh_v4l2_now_ms() - vfh_prepare_started_ms >= VFH_PREPARE_LIMIT_MS) {
                fprintf(stderr, "videofromhell: the hardware decoders are still loading\n");
                ready = false;
                break;
            }
            usleep(10000);
            continue;
        }
        if (done == vfh_prepare_pid && (!WIFEXITED(status) || WEXITSTATUS(status) != 0))
            fprintf(stderr, "videofromhell: not every hardware decoder is available\n");
        vfh_prepare_pid = 0;
    }
    pthread_mutex_unlock(&vfh_prepare_mutex);
    return ready;
}

/* The renderer samples 4:2:0 only. The hardware also decodes H.264 4:2:2, which
 * is rare enough to leave to software. */
static bool vfh_v4l2_format_drawable(enum AVPixelFormat software) {
    return software == AV_PIX_FMT_YUV420P || software == AV_PIX_FMT_YUVJ420P ||
           software == AV_PIX_FMT_YUV420P10;
}

/* FFmpeg asks once per stream configuration, and again without the hardware
 * format when the driver turned that configuration down. */
static enum AVPixelFormat vfh_v4l2_get_format(AVCodecContext *context,
                                              const enum AVPixelFormat *formats) {
    vfh_v4l2_state *state = context->opaque;
    enum AVPixelFormat software = AV_PIX_FMT_NONE;
    bool hardware = false;
    for (const enum AVPixelFormat *format = formats; *format != AV_PIX_FMT_NONE; format++) {
        const AVPixFmtDescriptor *descriptor = av_pix_fmt_desc_get(*format);
        if (*format == AV_PIX_FMT_DRM_PRIME) hardware = true;
        else if (descriptor && !(descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL) &&
                 software == AV_PIX_FMT_NONE) software = *format;
    }
    if (hardware && !state->refused && vfh_v4l2_format_drawable(software)) {
        state->offered = true;
        return AV_PIX_FMT_DRM_PRIME;
    }
    state->refused = true;
    return software;
}

bool vfh_v4l2_open(AVCodecContext **out, const AVCodecParameters *parameters) {
    *out = NULL;
    if (!parameters || (parameters->codec_id != AV_CODEC_ID_H264 &&
                        parameters->codec_id != AV_CODEC_ID_HEVC)) return false;
    if (!vfh_v4l2_wait_prepared()) return false;

    const AVCodec *codec = avcodec_find_decoder(parameters->codec_id);
    AVCodecContext *context = codec ? avcodec_alloc_context3(codec) : NULL;
    vfh_v4l2_state *state = calloc(1, sizeof(*state));
    if (!context || !state) goto failed;
    context->opaque = state;
    if (avcodec_parameters_to_context(context, parameters) < 0 ||
        av_hwdevice_ctx_create(&context->hw_device_ctx, AV_HWDEVICE_TYPE_V4L2REQUEST,
                               NULL, NULL, 0) < 0) goto failed;
    context->get_format = vfh_v4l2_get_format;
    /* Frame threads would only add delay and capture buffers here: the decoder
     * works on one frame at a time. */
    context->thread_count = 1;
    if (avcodec_open2(context, codec, NULL) < 0) goto failed;
    *out = context;
    return true;

failed:
    if (context) context->opaque = NULL;
    free(state);
    avcodec_free_context(&context);
    return false;
}

bool vfh_v4l2_refused(const AVCodecContext *context) {
    const vfh_v4l2_state *state = context ? context->opaque : NULL;
    return state && state->refused;
}

void vfh_v4l2_close(AVCodecContext **context) {
    if (!context || !*context) return;
    vfh_v4l2_state *state = (*context)->opaque;
    avcodec_free_context(context);
    free(state);
}
