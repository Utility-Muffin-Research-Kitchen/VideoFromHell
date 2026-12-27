#ifndef VFH_GL_VIDEO_H
#define VFH_GL_VIDEO_H

#include <stdbool.h>

#include <SDL.h>
#include <libavutil/frame.h>

/* Draws the decoder's dma-bufs with SDL's own GLES context, so a frame goes
 * from the decoder to the screen without the CPU reading it. Everything here
 * belongs to the thread that owns the renderer. */
typedef struct vfh_gl_video vfh_gl_video;

/* NULL when the renderer is not GLES 3 or cannot import NV12 dma-bufs. Video
 * then has to decode in software. */
vfh_gl_video *vfh_gl_video_create(SDL_Renderer *renderer);
void vfh_gl_video_destroy(vfh_gl_video *video);

/* Takes ownership of an AV_PIX_FMT_DRM_PRIME frame, also on failure. On false
 * nothing new is shown: the previous frame stays current when this one could not
 * be imported, and none is current after a GL error. */
bool vfh_gl_video_set_frame(vfh_gl_video *video, AVFrame *frame);
bool vfh_gl_video_has_frame(const vfh_gl_video *video);

/* Hands every buffer back to the decoder once the GPU has read it. */
void vfh_gl_video_clear(vfh_gl_video *video);

/* Draws the current frame, in the order of the surrounding SDL_Render calls.
 * The destination may reach beyond the screen. */
bool vfh_gl_video_draw(vfh_gl_video *video, const SDL_Rect *destination);

#endif
