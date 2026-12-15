/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_gl.c                                         *
 *   Mupen64Plus homepage: https://mupen64plus.org/                        *
 *   Copyright (C) 2026 iChris4                                            *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.          *
 * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

/* The few OpenGL calls the OpenXR host makes on the plugin's context. Only the
 * Windows (WGL) binding exists so far; elsewhere VR_Init fails cleanly. */

#include <stdio.h>
#include <string.h>

#include "vr_internal.h"

#if defined(_WIN32)
#include <GL/gl.h>

#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif

int vr_gl_fill_binding(void *binding_storage, size_t storage_size, const void **binding_out)
{
    XrGraphicsBindingOpenGLWin32KHR *binding = (XrGraphicsBindingOpenGLWin32KHR *) binding_storage;

    if (storage_size < sizeof(*binding))
        return 0;

    memset(binding, 0, sizeof(*binding));
    binding->type = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR;
    binding->hDC = wglGetCurrentDC();
    binding->hGLRC = wglGetCurrentContext();
    if (binding->hDC == NULL || binding->hGLRC == NULL)
        return 0;

    *binding_out = binding;
    return 1;
}

void vr_gl_get_version(int *major, int *minor)
{
    const char *version = (const char *) glGetString(GL_VERSION);
    *major = 0;
    *minor = 0;
    if (version != NULL)
        sscanf(version, "%d.%d", major, minor);
}

void vr_gl_flush(void)
{
    glFlush();
}

void vr_gl_disable_srgb_write(void)
{
    /* Swapchain images are sRGB: the plugin's output is already gamma encoded and
     * must be stored as is, so the hardware conversion stays off. */
    glDisable(GL_FRAMEBUFFER_SRGB);
    while (glGetError() != GL_NO_ERROR) {}
}

/* ---- simulated headset (vr_sim.c). The plugin caches GL bindings, so every
 * binding touched here is put back as it was. */

#ifndef GL_PIXEL_PACK_BUFFER
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EF
#endif
#ifndef GL_BGR
#define GL_BGR 0x80E0
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

typedef void (APIENTRY *vr_glBindBuffer_t)(GLenum target, GLuint buffer);

static vr_glBindBuffer_t vr_gl_bind_buffer(void)
{
    static vr_glBindBuffer_t bind = NULL;
    if (bind == NULL)
        bind = (vr_glBindBuffer_t) (void (*)(void)) wglGetProcAddress("glBindBuffer");
    return bind;
}

int vr_gl_sim_create_textures(uint32_t *names, unsigned int count, unsigned int width, unsigned int height)
{
    vr_glBindBuffer_t bind_buffer = vr_gl_bind_buffer();
    GLint texture = 0, unpack = 0;
    unsigned int i;

    while (glGetError() != GL_NO_ERROR) {}
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
    if (unpack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_UNPACK_BUFFER, 0);

    glGenTextures((GLsizei) count, (GLuint *) names);
    for (i = 0; i < count; ++i) {
        glBindTexture(GL_TEXTURE_2D, names[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei) width, (GLsizei) height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }

    glBindTexture(GL_TEXTURE_2D, (GLuint) texture);
    if (unpack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_UNPACK_BUFFER, (GLuint) unpack);
    return glGetError() == GL_NO_ERROR;
}

void vr_gl_sim_delete_textures(uint32_t *names, unsigned int count)
{
    unsigned int i;
    for (i = 0; i < count; ++i) {
        if (names[i] != 0)
            glDeleteTextures(1, (const GLuint *) &names[i]);
        names[i] = 0;
    }
}

static void put_le32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8);
    p[2] = (unsigned char) (v >> 16); p[3] = (unsigned char) (v >> 24);
}

/* A 24-bit bottom-up BMP: the row order and 4-byte row padding of a GL_BGR read. */
int vr_gl_sim_write_bmp(uint32_t name, unsigned int width, unsigned int height, const char *path)
{
    vr_glBindBuffer_t bind_buffer = vr_gl_bind_buffer();
    const uint32_t stride = (width * 3 + 3) & ~3u;
    const uint32_t size = stride * height;
    unsigned char header[54];
    unsigned char *pixels;
    GLint texture = 0, pack = 0, alignment = 4, row_length = 0, skip_rows = 0, skip_pixels = 0;
    FILE *file;
    int ok;

    pixels = (unsigned char *) malloc(size);
    if (pixels == NULL)
        return 0;

    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
    glGetIntegerv(GL_PACK_ROW_LENGTH, &row_length);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &skip_rows);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &skip_pixels);
    if (pack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);

    glBindTexture(GL_TEXTURE_2D, name);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_BGR, GL_UNSIGNED_BYTE, pixels);

    glBindTexture(GL_TEXTURE_2D, (GLuint) texture);
    glPixelStorei(GL_PACK_ALIGNMENT, alignment);
    glPixelStorei(GL_PACK_ROW_LENGTH, row_length);
    glPixelStorei(GL_PACK_SKIP_ROWS, skip_rows);
    glPixelStorei(GL_PACK_SKIP_PIXELS, skip_pixels);
    if (pack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_PACK_BUFFER, (GLuint) pack);

    memset(header, 0, sizeof(header));
    header[0] = 'B'; header[1] = 'M';
    put_le32(header + 2, sizeof(header) + size);
    put_le32(header + 10, sizeof(header));
    put_le32(header + 14, 40);
    put_le32(header + 18, width);
    put_le32(header + 22, height);
    header[26] = 1;
    header[28] = 24;
    put_le32(header + 34, size);

    file = fopen(path, "wb");
    ok = file != NULL
      && fwrite(header, 1, sizeof(header), file) == sizeof(header)
      && fwrite(pixels, 1, size, file) == size;
    if (file != NULL)
        fclose(file);
    free(pixels);
    return ok;
}

/* ---- copies of the eye images for the agent (vr_agent.c). The copy is raw
 * (glCopyImageSubData): an sRGB image's bytes stay as they are, which a blit
 * would decode on some drivers. */

typedef void (APIENTRY *vr_glCopyImageSubData_t)(GLuint src, GLenum src_target, GLint src_level, GLint src_x,
                                                 GLint src_y, GLint src_z, GLuint dst, GLenum dst_target,
                                                 GLint dst_level, GLint dst_x, GLint dst_y, GLint dst_z,
                                                 GLsizei width, GLsizei height, GLsizei depth);

int vr_gl_copy_image(uint32_t source, uint32_t *copy, unsigned int *copy_width, unsigned int *copy_height,
                     unsigned int width, unsigned int height)
{
    static vr_glCopyImageSubData_t copy_image = NULL;
    static int looked_up = 0;

    if (!looked_up) {
        copy_image = (vr_glCopyImageSubData_t) (void (*)(void)) wglGetProcAddress("glCopyImageSubData");
        looked_up = 1;
    }
    if (copy_image == NULL || source == 0 || width == 0 || height == 0)
        return 0;

    if (*copy == 0 || *copy_width != width || *copy_height != height) {
        vr_gl_sim_delete_textures(copy, 1);
        if (!vr_gl_sim_create_textures(copy, 1, width, height)) {
            vr_gl_sim_delete_textures(copy, 1);
            return 0;
        }
        *copy_width = width;
        *copy_height = height;
    }

    while (glGetError() != GL_NO_ERROR) {}
    copy_image(source, GL_TEXTURE_2D, 0, 0, 0, 0, *copy, GL_TEXTURE_2D, 0, 0, 0, 0,
               (GLsizei) width, (GLsizei) height, 1);
    return glGetError() == GL_NO_ERROR;
}

int vr_gl_read_rgba(uint32_t texture, void *pixels)
{
    vr_glBindBuffer_t bind_buffer = vr_gl_bind_buffer();
    GLint bound = 0, pack = 0, alignment = 4, row_length = 0, skip_rows = 0, skip_pixels = 0;

    while (glGetError() != GL_NO_ERROR) {}
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    glGetIntegerv(GL_PACK_ALIGNMENT, &alignment);
    glGetIntegerv(GL_PACK_ROW_LENGTH, &row_length);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &skip_rows);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &skip_pixels);
    if (pack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_PACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);

    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    glBindTexture(GL_TEXTURE_2D, (GLuint) bound);
    glPixelStorei(GL_PACK_ALIGNMENT, alignment);
    glPixelStorei(GL_PACK_ROW_LENGTH, row_length);
    glPixelStorei(GL_PACK_SKIP_ROWS, skip_rows);
    glPixelStorei(GL_PACK_SKIP_PIXELS, skip_pixels);
    if (pack != 0 && bind_buffer != NULL)
        bind_buffer(GL_PIXEL_PACK_BUFFER, (GLuint) pack);
    return glGetError() == GL_NO_ERROR;
}

#else

int vr_gl_fill_binding(void *binding_storage, size_t storage_size, const void **binding_out)
{
    (void) binding_storage; (void) storage_size; (void) binding_out;
    return 0;
}

void vr_gl_get_version(int *major, int *minor)
{
    *major = 0;
    *minor = 0;
}

void vr_gl_flush(void) {}

void vr_gl_disable_srgb_write(void) {}

int vr_gl_sim_create_textures(uint32_t *names, unsigned int count, unsigned int width, unsigned int height)
{
    (void) names; (void) count; (void) width; (void) height;
    return 0;
}

void vr_gl_sim_delete_textures(uint32_t *names, unsigned int count)
{
    (void) names; (void) count;
}

int vr_gl_sim_write_bmp(uint32_t name, unsigned int width, unsigned int height, const char *path)
{
    (void) name; (void) width; (void) height; (void) path;
    return 0;
}

int vr_gl_copy_image(uint32_t source, uint32_t *copy, unsigned int *copy_width, unsigned int *copy_height,
                     unsigned int width, unsigned int height)
{
    (void) source; (void) copy; (void) copy_width; (void) copy_height; (void) width; (void) height;
    return 0;
}

int vr_gl_read_rgba(uint32_t texture, void *pixels)
{
    (void) texture; (void) pixels;
    return 0;
}

#endif
