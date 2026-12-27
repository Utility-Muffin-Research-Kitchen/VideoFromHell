#ifndef VFH_V4L2_H
#define VFH_V4L2_H

#include <stdbool.h>

#include <libavcodec/avcodec.h>

/* Hardware H.264 and HEVC on xylem, through FFmpeg's V4L2 Request API hwaccels.
 *
 * The decoder is an ordinary AVCodecContext that returns AV_PIX_FMT_DRM_PRIME
 * frames: dma-bufs that vfh_gl_video.h draws without a copy. FFmpeg's own
 * decoder parses the stream, so refusing one is only known once the first
 * packets went in; vfh_v4l2_refused() says so then. */

/* Start loading the decoder drivers, which xylem does not load at boot. Returns
 * at once; vfh_v4l2_open() waits for the result, up to 5 seconds after this. */
void vfh_v4l2_prepare(void);

/* False when the codec has no hardware decoder, the drivers are not there in
 * time, or the device cannot be opened. The caller then opens the software
 * decoder. */
bool vfh_v4l2_open(AVCodecContext **out, const AVCodecParameters *parameters);

/* The driver or the frame format did not suit this stream, so the context has
 * started to decode it in software, on one thread. Replace it. */
bool vfh_v4l2_refused(const AVCodecContext *context);

void vfh_v4l2_close(AVCodecContext **context);

#endif
