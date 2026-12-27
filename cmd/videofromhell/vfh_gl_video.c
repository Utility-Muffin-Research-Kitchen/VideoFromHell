#include "vfh_gl_video.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <libavutil/hwcontext_drm.h>

/* SDL's GLES2 renderer binds its textures on units 0 to 2 and remembers what it
 * bound there. This unit is ours alone. */
#define VFH_GL_UNIT 7

/* Frames the GPU may still be reading after a newer one replaced them. */
#define VFH_GL_RETIRED_MAX 4

#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif

#define VFH_GL_FUNCTIONS(X) \
    X(PFNGLGETSTRINGPROC, GetString) \
    X(PFNGLGETINTEGERVPROC, GetIntegerv) \
    X(PFNGLISENABLEDPROC, IsEnabled) \
    X(PFNGLENABLEPROC, Enable) \
    X(PFNGLDISABLEPROC, Disable) \
    X(PFNGLVIEWPORTPROC, Viewport) \
    X(PFNGLCREATESHADERPROC, CreateShader) \
    X(PFNGLSHADERSOURCEPROC, ShaderSource) \
    X(PFNGLCOMPILESHADERPROC, CompileShader) \
    X(PFNGLGETSHADERIVPROC, GetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) \
    X(PFNGLDELETESHADERPROC, DeleteShader) \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
    X(PFNGLATTACHSHADERPROC, AttachShader) \
    X(PFNGLLINKPROGRAMPROC, LinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
    X(PFNGLDELETEPROGRAMPROC, DeleteProgram) \
    X(PFNGLUSEPROGRAMPROC, UseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, Uniform1i) \
    X(PFNGLUNIFORM3FVPROC, Uniform3fv) \
    X(PFNGLUNIFORM4FPROC, Uniform4f) \
    X(PFNGLUNIFORMMATRIX3FVPROC, UniformMatrix3fv) \
    X(PFNGLGENTEXTURESPROC, GenTextures) \
    X(PFNGLDELETETEXTURESPROC, DeleteTextures) \
    X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
    X(PFNGLBINDTEXTUREPROC, BindTexture) \
    X(PFNGLTEXPARAMETERIPROC, TexParameteri) \
    X(PFNGLDRAWARRAYSPROC, DrawArrays) \
    X(PFNGLGETERRORPROC, GetError) \
    X(PFNGLFENCESYNCPROC, FenceSync) \
    X(PFNGLCLIENTWAITSYNCPROC, ClientWaitSync) \
    X(PFNGLDELETESYNCPROC, DeleteSync)

typedef struct {
    AVFrame *frame;     /* keeps the capture buffer away from the decoder */
    EGLImageKHR image;
    GLsync fence;       /* after the last draw that read it */
} vfh_gl_frame;

struct vfh_gl_video {
    SDL_Renderer *renderer;
    EGLDisplay display;
#define VFH_GL_DECLARE(type, name) type name;
    VFH_GL_FUNCTIONS(VFH_GL_DECLARE)
#undef VFH_GL_DECLARE
    PFNEGLCREATEIMAGEKHRPROC CreateImage;
    PFNEGLDESTROYIMAGEKHRPROC DestroyImage;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC ImageTargetTexture;
    GLuint program;
    GLuint texture;
    GLint position_uniform;
    GLint source_uniform;
    GLint offset_uniform;
    GLint matrix_uniform;
    vfh_gl_frame current;
    vfh_gl_frame retired[VFH_GL_RETIRED_MAX];
    int retired_count;
};

/* No vertex attributes: SDL's stay as they are. */
static const char VFH_GL_VERTEX[] =
    "#version 300 es\n"
    "uniform vec4 position;\n"
    "uniform vec4 source;\n"
    "out vec2 coordinate;\n"
    "void main() {\n"
    "    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
    "    coordinate = source.xy + corner * source.zw;\n"
    "    gl_Position = vec4(position.xy + corner * position.zw, 0.0, 1.0);\n"
    "}\n";

/* EXT_YUV_target samples the planes with filtering but without converting them,
 * for 8-bit NV12 and packed 10-bit NV15 alike. The conversion is ours, so it
 * follows the stream and not the driver's default. */
static const char VFH_GL_FRAGMENT[] =
    "#version 300 es\n"
    "#extension GL_OES_EGL_image_external_essl3 : require\n"
    "#extension GL_EXT_YUV_target : require\n"
    "precision highp float;\n"
    "uniform __samplerExternal2DY2YEXT frame;\n"
    "uniform vec3 offset;\n"
    "uniform mat3 matrix;\n"
    "in vec2 coordinate;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    color = vec4(clamp(matrix * (texture(frame, coordinate).xyz - offset), 0.0, 1.0), 1.0);\n"
    "}\n";

static bool vfh_gl_has_word(const char *list, const char *word) {
    size_t length = strlen(word);
    for (const char *at = list; at && (at = strstr(at, word)) != NULL; at += length)
        if ((at == list || at[-1] == ' ') && (at[length] == ' ' || at[length] == '\0'))
            return true;
    return false;
}

static GLuint vfh_gl_shader(vfh_gl_video *video, GLenum type, const char *source) {
    GLuint shader = video->CreateShader(type);
    GLint compiled = GL_FALSE;
    video->ShaderSource(shader, 1, &source, NULL);
    video->CompileShader(shader);
    video->GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled) return shader;
    char message[512] = "";
    video->GetShaderInfoLog(shader, (GLsizei)sizeof(message), NULL, message);
    fprintf(stderr, "videofromhell: video shader: %s\n", message);
    video->DeleteShader(shader);
    return 0;
}

static bool vfh_gl_build_program(vfh_gl_video *video) {
    GLuint vertex = vfh_gl_shader(video, GL_VERTEX_SHADER, VFH_GL_VERTEX);
    GLuint fragment = vfh_gl_shader(video, GL_FRAGMENT_SHADER, VFH_GL_FRAGMENT);
    GLint linked = GL_FALSE;
    if (vertex && fragment) {
        video->program = video->CreateProgram();
        video->AttachShader(video->program, vertex);
        video->AttachShader(video->program, fragment);
        video->LinkProgram(video->program);
        video->GetProgramiv(video->program, GL_LINK_STATUS, &linked);
    }
    if (vertex) video->DeleteShader(vertex);
    if (fragment) video->DeleteShader(fragment);
    if (!linked) return false;
    video->position_uniform = video->GetUniformLocation(video->program, "position");
    video->source_uniform = video->GetUniformLocation(video->program, "source");
    video->offset_uniform = video->GetUniformLocation(video->program, "offset");
    video->matrix_uniform = video->GetUniformLocation(video->program, "matrix");
    GLint program = 0;
    video->GetIntegerv(GL_CURRENT_PROGRAM, &program);
    video->UseProgram(video->program);
    video->Uniform1i(video->GetUniformLocation(video->program, "frame"), VFH_GL_UNIT);
    video->UseProgram((GLuint)program);
    return true;
}

vfh_gl_video *vfh_gl_video_create(SDL_Renderer *renderer) {
    SDL_RendererInfo info;
    if (!renderer || SDL_GetRendererInfo(renderer, &info) != 0 ||
        strcmp(info.name, "opengles2") != 0) return NULL;
    /* Makes the renderer's context current. */
    (void)SDL_RenderFlush(renderer);

    vfh_gl_video *video = calloc(1, sizeof(*video));
    if (!video) return NULL;
    video->renderer = renderer;
    bool loaded = true;
#define VFH_GL_LOAD(type, name) \
    video->name = (type)SDL_GL_GetProcAddress("gl" #name); \
    loaded = loaded && video->name;
    VFH_GL_FUNCTIONS(VFH_GL_LOAD)
#undef VFH_GL_LOAD
    video->CreateImage = (PFNEGLCREATEIMAGEKHRPROC)SDL_GL_GetProcAddress("eglCreateImageKHR");
    video->DestroyImage = (PFNEGLDESTROYIMAGEKHRPROC)SDL_GL_GetProcAddress("eglDestroyImageKHR");
    video->ImageTargetTexture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
        SDL_GL_GetProcAddress("glEGLImageTargetTexture2DOES");
    PFNEGLGETCURRENTDISPLAYPROC get_display =
        (PFNEGLGETCURRENTDISPLAYPROC)SDL_GL_GetProcAddress("eglGetCurrentDisplay");
    PFNEGLQUERYSTRINGPROC query_string =
        (PFNEGLQUERYSTRINGPROC)SDL_GL_GetProcAddress("eglQueryString");
    const char *why = NULL;
    if (!loaded || !video->CreateImage || !video->DestroyImage ||
        !video->ImageTargetTexture || !get_display || !query_string) {
        why = "a GLES 3 or EGL function is missing";
        goto failed;
    }
    video->display = get_display();
    const char *gl = (const char *)video->GetString(GL_EXTENSIONS);
    const char *egl = video->display != EGL_NO_DISPLAY
                    ? query_string(video->display, EGL_EXTENSIONS) : NULL;
    if (!vfh_gl_has_word(gl, "GL_EXT_YUV_target") ||
        !vfh_gl_has_word(gl, "GL_OES_EGL_image_external_essl3") ||
        !vfh_gl_has_word(egl, "EGL_EXT_image_dma_buf_import")) {
        why = "the driver cannot sample YUV dma-bufs";
        goto failed;
    }
    if (!vfh_gl_build_program(video)) {
        why = "the shader did not build";
        goto failed;
    }
    return video;

failed:
    fprintf(stderr, "videofromhell: no direct video display: %s\n", why);
    if (video->program) video->DeleteProgram(video->program);
    free(video);
    return NULL;
}

/* Binds the texture on our unit, which it leaves active. */
static void vfh_gl_bind_texture(vfh_gl_video *video) {
    video->ActiveTexture(GL_TEXTURE0 + VFH_GL_UNIT);
    if (video->texture) {
        video->BindTexture(GL_TEXTURE_EXTERNAL_OES, video->texture);
        return;
    }
    video->GenTextures(1, &video->texture);
    video->BindTexture(GL_TEXTURE_EXTERNAL_OES, video->texture);
    video->TexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    video->TexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    video->TexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    video->TexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

/* A texture holds on to the last buffer it was given, also after its image is
 * gone. Only deleting it lets go. */
static void vfh_gl_drop_texture(vfh_gl_video *video) {
    video->DeleteTextures(1, &video->texture);
    video->texture = 0;
}

static void vfh_gl_release(vfh_gl_video *video, vfh_gl_frame *frame) {
    if (frame->fence) video->DeleteSync(frame->fence);
    if (frame->image != EGL_NO_IMAGE_KHR) video->DestroyImage(video->display, frame->image);
    av_frame_free(&frame->frame);
    memset(frame, 0, sizeof(*frame));
}

/* Hands back retired frames the GPU is done with, oldest first, and waits only
 * for as many as `keep` leaves no room for. */
static void vfh_gl_reap(vfh_gl_video *video, int keep) {
    int done = 0;
    while (done < video->retired_count) {
        vfh_gl_frame *frame = &video->retired[done];
        if (frame->fence) {
            GLuint64 wait = video->retired_count - done > keep ? UINT64_C(100000000) : 0;
            GLenum state = video->ClientWaitSync(frame->fence, GL_SYNC_FLUSH_COMMANDS_BIT, wait);
            if (state == GL_TIMEOUT_EXPIRED && !wait) break;
        }
        vfh_gl_release(video, frame);
        done++;
    }
    video->retired_count -= done;
    memmove(video->retired, video->retired + done,
            (size_t)video->retired_count * sizeof(video->retired[0]));
}

static void vfh_gl_retire_current(vfh_gl_video *video) {
    if (!video->current.frame) return;
    vfh_gl_reap(video, VFH_GL_RETIRED_MAX - 1);
    video->retired[video->retired_count++] = video->current;
    memset(&video->current, 0, sizeof(video->current));
}

void vfh_gl_video_clear(vfh_gl_video *video) {
    if (!video) return;
    (void)SDL_RenderFlush(video->renderer);
    vfh_gl_retire_current(video);
    vfh_gl_reap(video, 0);
    vfh_gl_drop_texture(video);
}

void vfh_gl_video_destroy(vfh_gl_video *video) {
    if (!video) return;
    vfh_gl_video_clear(video);
    video->DeleteProgram(video->program);
    free(video);
}

bool vfh_gl_video_has_frame(const vfh_gl_video *video) {
    return video && video->current.frame;
}

/* One image over both planes. The width and height are the visible picture's,
 * not the buffer's, so filtering stops at its edge instead of at the padding. */
static EGLImageKHR vfh_gl_import(vfh_gl_video *video, const AVFrame *frame) {
    const AVDRMFrameDescriptor *descriptor = (const AVDRMFrameDescriptor *)frame->data[0];
    if (!descriptor || descriptor->nb_layers != 1 || descriptor->layers[0].nb_planes != 2)
        return EGL_NO_IMAGE_KHR;
    const AVDRMLayerDescriptor *layer = &descriptor->layers[0];
    if (layer->format != DRM_FORMAT_NV12 && layer->format != DRM_FORMAT_NV15)
        return EGL_NO_IMAGE_KHR;
    for (int i = 0; i < descriptor->nb_objects; i++)
        if (descriptor->objects[i].format_modifier != DRM_FORMAT_MOD_LINEAR &&
            descriptor->objects[i].format_modifier != DRM_FORMAT_MOD_INVALID)
            return EGL_NO_IMAGE_KHR;
    const AVDRMPlaneDescriptor *luma = &layer->planes[0];
    const AVDRMPlaneDescriptor *chroma = &layer->planes[1];
    const EGLint attributes[] = {
        EGL_WIDTH, (frame->width + 1) & ~1,
        EGL_HEIGHT, (frame->height + 1) & ~1,
        EGL_LINUX_DRM_FOURCC_EXT, (EGLint)layer->format,
        EGL_DMA_BUF_PLANE0_FD_EXT, descriptor->objects[luma->object_index].fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT, (EGLint)luma->offset,
        EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)luma->pitch,
        EGL_DMA_BUF_PLANE1_FD_EXT, descriptor->objects[chroma->object_index].fd,
        EGL_DMA_BUF_PLANE1_OFFSET_EXT, (EGLint)chroma->offset,
        EGL_DMA_BUF_PLANE1_PITCH_EXT, (EGLint)chroma->pitch,
        EGL_NONE,
    };
    return video->CreateImage(video->display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT,
                              NULL, attributes);
}

/* YUV to RGB for this stream. Untagged files get SDL's rule, which the software
 * path follows too: BT.709 above standard definition, BT.601 below. */
static void vfh_gl_set_conversion(vfh_gl_video *video, const AVFrame *frame, bool ten_bit) {
    double kr = 0.299, kb = 0.114;
    switch (frame->colorspace) {
        case AVCOL_SPC_BT709:
            kr = 0.2126; kb = 0.0722;
            break;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            kr = 0.2627; kb = 0.0593;
            break;
        case AVCOL_SPC_BT470BG:
        case AVCOL_SPC_SMPTE170M:
            break;
        default:
            if (frame->height > 576) { kr = 0.2126; kb = 0.0722; }
            break;
    }
    double kg = 1.0 - kr - kb;
    double top = ten_bit ? 1023.0 : 255.0;
    double unit = ten_bit ? 4.0 : 1.0;
    bool full = frame->color_range == AVCOL_RANGE_JPEG;
    double y_scale = full ? 1.0 : top / (219.0 * unit);
    double c_scale = full ? 1.0 : top / (224.0 * unit);
    const GLfloat offset[3] = {
        (GLfloat)(full ? 0.0 : 16.0 * unit / top),
        (GLfloat)(128.0 * unit / top),
        (GLfloat)(128.0 * unit / top),
    };
    const GLfloat matrix[9] = {     /* by column: Y, Cb, Cr */
        (GLfloat)y_scale, (GLfloat)y_scale, (GLfloat)y_scale,
        0.0f, (GLfloat)(-2.0 * kb * (1.0 - kb) / kg * c_scale),
        (GLfloat)(2.0 * (1.0 - kb) * c_scale),
        (GLfloat)(2.0 * (1.0 - kr) * c_scale),
        (GLfloat)(-2.0 * kr * (1.0 - kr) / kg * c_scale), 0.0f,
    };
    video->Uniform3fv(video->offset_uniform, 1, offset);
    video->UniformMatrix3fv(video->matrix_uniform, 1, GL_FALSE, matrix);
}

bool vfh_gl_video_set_frame(vfh_gl_video *video, AVFrame *frame) {
    if (!video || !frame || frame->format != AV_PIX_FMT_DRM_PRIME) {
        av_frame_free(&frame);
        return false;
    }
    (void)SDL_RenderFlush(video->renderer);
    EGLImageKHR image = vfh_gl_import(video, frame);
    if (image == EGL_NO_IMAGE_KHR) {
        av_frame_free(&frame);
        return false;
    }
    vfh_gl_retire_current(video);
    video->current.frame = frame;
    video->current.image = image;

    while (video->GetError() != GL_NO_ERROR) { }
    vfh_gl_bind_texture(video);
    video->ImageTargetTexture(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)image);
    video->ActiveTexture(GL_TEXTURE0);
    if (video->GetError() != GL_NO_ERROR) {
        vfh_gl_release(video, &video->current);
        vfh_gl_drop_texture(video);
        return false;
    }

    const AVDRMFrameDescriptor *descriptor = (const AVDRMFrameDescriptor *)frame->data[0];
    GLint program = 0;
    video->GetIntegerv(GL_CURRENT_PROGRAM, &program);
    video->UseProgram(video->program);
    vfh_gl_set_conversion(video, frame, descriptor->layers[0].format == DRM_FORMAT_NV15);
    /* FFmpeg takes the right and bottom crop off a hardware frame's size and
     * leaves the left and top to the caller. */
    float width = (float)((frame->width + 1) & ~1);
    float height = (float)((frame->height + 1) & ~1);
    /* One pixel further in, so filtering does not reach what was cropped off. */
    int left = frame->crop_left ? (int)frame->crop_left + 1 : 0;
    int top = frame->crop_top ? (int)frame->crop_top + 1 : 0;
    video->Uniform4f(video->source_uniform, (float)left / width, (float)top / height,
                     (float)(frame->width - left) / width,
                     (float)(frame->height - top) / height);
    video->UseProgram((GLuint)program);
    return true;
}

bool vfh_gl_video_draw(vfh_gl_video *video, const SDL_Rect *destination) {
    int width = 0, height = 0;
    if (!vfh_gl_video_has_frame(video) || !destination ||
        SDL_GetRendererOutputSize(video->renderer, &width, &height) != 0 ||
        width <= 0 || height <= 0) return false;
    (void)SDL_RenderFlush(video->renderer);

    GLint program = 0, viewport[4] = { 0 };
    video->GetIntegerv(GL_CURRENT_PROGRAM, &program);
    video->GetIntegerv(GL_VIEWPORT, viewport);
    GLboolean blend = video->IsEnabled(GL_BLEND);
    GLboolean scissor = video->IsEnabled(GL_SCISSOR_TEST);
    if (blend) video->Disable(GL_BLEND);
    if (scissor) video->Disable(GL_SCISSOR_TEST);

    video->Viewport(0, 0, width, height);
    video->UseProgram(video->program);
    /* Top left, then towards the bottom right: GL's y axis points up. */
    video->Uniform4f(video->position_uniform,
                     2.0f * (float)destination->x / (float)width - 1.0f,
                     1.0f - 2.0f * (float)destination->y / (float)height,
                     2.0f * (float)destination->w / (float)width,
                     -2.0f * (float)destination->h / (float)height);
    video->DrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    video->UseProgram((GLuint)program);
    video->Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (blend) video->Enable(GL_BLEND);
    if (scissor) video->Enable(GL_SCISSOR_TEST);

    if (video->current.fence) video->DeleteSync(video->current.fence);
    video->current.fence = video->FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    vfh_gl_reap(video, VFH_GL_RETIRED_MAX);
    return true;
}
