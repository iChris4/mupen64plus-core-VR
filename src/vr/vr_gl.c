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

#endif
