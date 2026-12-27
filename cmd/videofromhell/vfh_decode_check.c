/* Test-only: decodes a film or a raw H.264/HEVC stream through vfh_v4l2 and
 * prints one line with the number of pictures, how they were decoded and the
 * MD5 over all of them, laid out as conformance suites do: planar, 8 bits or 10
 * bits in 16. With --time it leaves the pictures alone and only measures. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>

#include <drm_fourcc.h>
#include <linux/dma-buf.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/md5.h>
#include <libavutil/pixdesc.h>

#include "vfh_v4l2.h"

typedef struct {
    struct AVMD5 *md5;
    bool timing;
    unsigned hardware;
    unsigned software;
    unsigned corrupt;
    unsigned failed;
} vfh_check;

static double vfh_check_now(void) {
    struct timespec now = { 0 };
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

/* Four 10-bit samples in five bytes, lowest bits first. */
static unsigned vfh_check_nv15(const uint8_t *row, int index) {
    const uint8_t *group = row + index / 4 * 5;
    int bit = index % 4 * 10;
    return ((unsigned)group[bit / 8] | (unsigned)group[bit / 8 + 1] << 8) >> (bit % 8) & 0x3ff;
}

static void vfh_check_plane(vfh_check *check, const uint8_t *data, ptrdiff_t pitch, int x, int y,
                            int width, int height, int step, bool packed) {
    uint8_t *line = malloc((size_t)width * 2);
    uint8_t *copy = malloc((size_t)pitch);
    if (!line || !copy) abort();
    for (int row = 0; row < height; row++) {
        /* The buffer is uncached: read it once. */
        memcpy(copy, data + (ptrdiff_t)(y + row) * pitch, (size_t)pitch);
        for (int column = 0; column < width; column++) {
            int index = x + column * step;
            if (packed) {
                unsigned sample = vfh_check_nv15(copy, index);
                line[column * 2] = (uint8_t)sample;
                line[column * 2 + 1] = (uint8_t)(sample >> 8);
            } else {
                line[column] = copy[index];
            }
        }
        av_md5_update(check->md5, line, (size_t)width * (packed ? 2 : 1));
    }
    free(copy);
    free(line);
}

static bool vfh_check_hardware_frame(vfh_check *check, const AVFrame *frame) {
    const AVDRMFrameDescriptor *drm = (const AVDRMFrameDescriptor *)frame->data[0];
    const AVDRMLayerDescriptor *layer = &drm->layers[0];
    bool packed = layer->format == DRM_FORMAT_NV15;
    if (drm->nb_objects != 1 || layer->nb_planes != 2 ||
        (!packed && layer->format != DRM_FORMAT_NV12)) return false;
    size_t size = drm->objects[0].size;
    uint8_t *data = mmap(NULL, size, PROT_READ, MAP_SHARED, drm->objects[0].fd, 0);
    if (data == MAP_FAILED) return false;
    struct dma_buf_sync sync = { .flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
    (void)ioctl(drm->objects[0].fd, DMA_BUF_IOCTL_SYNC, &sync);
    int left = (int)frame->crop_left, top = (int)frame->crop_top;
    int width = frame->width - left, height = frame->height - top;
    const uint8_t *luma = data + layer->planes[0].offset;
    const uint8_t *chroma = data + layer->planes[1].offset;
    ptrdiff_t pitch = layer->planes[1].pitch;
    vfh_check_plane(check, luma, layer->planes[0].pitch, left, top, width, height, 1, packed);
    for (int plane = 0; plane < 2; plane++)
        vfh_check_plane(check, chroma, pitch, left / 2 * 2 + plane, top / 2, (width + 1) / 2,
                        (height + 1) / 2, 2, packed);
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    (void)ioctl(drm->objects[0].fd, DMA_BUF_IOCTL_SYNC, &sync);
    munmap(data, size);
    return true;
}

static void vfh_check_software_frame(vfh_check *check, const AVFrame *frame) {
    const AVPixFmtDescriptor *format = av_pix_fmt_desc_get(frame->format);
    for (int plane = 0; plane < format->nb_components; plane++) {
        int width = plane ? AV_CEIL_RSHIFT(frame->width, format->log2_chroma_w) : frame->width;
        int height = plane ? AV_CEIL_RSHIFT(frame->height, format->log2_chroma_h) : frame->height;
        for (int row = 0; row < height; row++)
            av_md5_update(check->md5, frame->data[plane] + (ptrdiff_t)row * frame->linesize[plane],
                          (size_t)width * (format->comp[0].depth > 8 ? 2 : 1));
    }
}

static void vfh_check_packet(vfh_check *check, AVCodecContext *codec, const AVPacket *packet,
                             AVFrame *frame) {
    if (avcodec_send_packet(codec, packet) < 0) check->failed++;
    int result;
    while ((result = avcodec_receive_frame(codec, frame)) >= 0) {
        if (frame->decode_error_flags) check->corrupt++;
        if (frame->format == AV_PIX_FMT_DRM_PRIME) {
            check->hardware++;
            if (!check->timing && !vfh_check_hardware_frame(check, frame)) check->failed++;
        } else {
            check->software++;
            if (!check->timing) vfh_check_software_frame(check, frame);
        }
        av_frame_unref(frame);
    }
    if (result != AVERROR(EAGAIN) && result != AVERROR_EOF) check->failed++;
}

/* The pak's FFmpeg has no demuxer for a bare stream, only the parsers. */
static bool vfh_check_raw(vfh_check *check, const char *path, enum AVCodecID id) {
    AVCodecParameters *parameters = avcodec_parameters_alloc();
    AVCodecParserContext *parser = av_parser_init(id);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    AVCodecContext *codec = NULL;
    FILE *file = fopen(path, "rb");
    static uint8_t buffer[65536 + AV_INPUT_BUFFER_PADDING_SIZE];
    bool ok = false;
    if (!parameters || !parser || !packet || !frame || !file) goto done;
    parameters->codec_type = AVMEDIA_TYPE_VIDEO;
    parameters->codec_id = id;
    /* A container says how far pictures are reordered. Without one the H.264
     * decoder starts at none and loses the first pictures that need it. */
    parameters->video_delay = 16;
    if (!vfh_v4l2_open(&codec, parameters)) goto done;
    for (bool end = false; !end;) {
        size_t size = fread(buffer, 1, 65536, file);
        const uint8_t *data = buffer;
        end = size == 0;
        do {
            int used = av_parser_parse2(parser, codec, &packet->data, &packet->size, data,
                                        (int)size, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
            if (used < 0) goto done;
            data += used;
            size -= (size_t)used;
            if (packet->size) vfh_check_packet(check, codec, packet, frame);
        } while (size > 0);
    }
    vfh_check_packet(check, codec, NULL, frame);
    ok = true;
done:
    if (file) fclose(file);
    vfh_v4l2_close(&codec);
    av_frame_free(&frame);
    av_packet_free(&packet);
    av_parser_close(parser);
    avcodec_parameters_free(&parameters);
    return ok;
}

static bool vfh_check_film(vfh_check *check, const char *path) {
    AVFormatContext *format = NULL;
    AVCodecContext *codec = NULL;
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    bool ok = false;
    if (!packet || !frame || avformat_open_input(&format, path, NULL, NULL) < 0 ||
        avformat_find_stream_info(format, NULL) < 0) goto done;
    int stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (stream < 0 || !vfh_v4l2_open(&codec, format->streams[stream]->codecpar)) goto done;
    while (av_read_frame(format, packet) >= 0) {
        if (packet->stream_index == stream) vfh_check_packet(check, codec, packet, frame);
        av_packet_unref(packet);
    }
    vfh_check_packet(check, codec, NULL, frame);
    ok = true;
done:
    vfh_v4l2_close(&codec);
    avformat_close_input(&format);
    av_frame_free(&frame);
    av_packet_free(&packet);
    return ok;
}

int main(int argc, char **argv) {
    vfh_check check = { .timing = argc > 2 && strcmp(argv[1], "--time") == 0 };
    const char *path = argv[argc - 1];
    const char *codec = argc > 2 && !check.timing ? argv[1] : NULL;
    if (argc != 2 && argc != 3) {
        fprintf(stderr, "usage: %s [h264|hevc|--time] FILE\n", argv[0]);
        return 64;
    }
    check.md5 = av_md5_alloc();
    if (!check.md5) return 1;
    av_md5_init(check.md5);
    vfh_v4l2_prepare();
    double start = vfh_check_now();
    bool ok = codec ? vfh_check_raw(&check, path, strcmp(codec, "hevc") == 0 ? AV_CODEC_ID_HEVC
                                                                             : AV_CODEC_ID_H264)
                    : vfh_check_film(&check, path);
    double elapsed = vfh_check_now() - start;
    uint8_t digest[16];
    av_md5_final(check.md5, digest);
    for (int i = 0; i < 16; i++) printf("%02x", digest[i]);
    printf(" hw=%u sw=%u corrupt=%u failed=%u fps=%.1f%s\n", check.hardware, check.software,
           check.corrupt, check.failed, (check.hardware + check.software) / elapsed,
           ok ? "" : " NOT DECODED");
    av_free(check.md5);
    return ok ? 0 : 1;
}
