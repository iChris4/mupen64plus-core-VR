/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_stub.c                                       *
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

/* The VR_* exports of a core built without VR support (VR=0), and the VR
 * functions of api/m64p_agent.h. */

#define M64P_CORE_PROTOTYPES 1
#include "api/m64p_agent.h"
#include "api/m64p_types.h"
#include "api/m64p_vr.h"

EXPORT int CALL VR_IsEnabled(void)
{
    return 0;
}

EXPORT m64p_error CALL VR_Init(m64p_vr_gfx_api api, const void *binding, m64p_vr_swapchain_info *info)
{
    (void) api; (void) binding; (void) info;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_Shutdown(void)
{
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_vr_state CALL VR_GetState(void)
{
    return M64VR_STATE_DISABLED;
}

EXPORT m64p_error CALL VR_GetFrame(m64p_vr_frame *frame)
{
    (void) frame;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_AcquireImage(int eye, uint64_t *image)
{
    (void) eye; (void) image;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_ReleaseImage(int eye)
{
    (void) eye;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_Submit(const m64p_vr_submit *submit)
{
    (void) submit;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_Recenter(void)
{
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_SetVRHead(const m64p_agent_head *head)
{
    (void) head;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_SetVRHands(const m64p_agent_hands *hands)
{
    (void) hands;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_GetVRInfo(m64p_agent_vr_info *info)
{
    (void) info;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_SetEyeCapture(int seconds)
{
    (void) seconds;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_ReadEye(int eye, void *pixels, size_t size, m64p_agent_eye_info *info)
{
    (void) eye; (void) pixels; (void) size; (void) info;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_ReadEyeScaled(int eye, int max_width, void *pixels, size_t size,
                                           m64p_agent_eye_info *info)
{
    (void) eye; (void) max_width; (void) pixels; (void) size; (void) info;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_SetVRAim(const m64p_agent_aim *aim)
{
    (void) aim;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_GetVRMenu(m64p_agent_vr_menu *menu)
{
    (void) menu;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL Agent_ReadVRMenu(void *pixels, size_t size, int *width, int *height)
{
    (void) pixels; (void) size; (void) width; (void) height;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuSetCallback(m64p_vr_menu_callback callback, void *context)
{
    (void) callback; (void) context;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuSetOpen(int open)
{
    (void) open;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuSetPick(int armed)
{
    (void) armed;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuShowToast(unsigned int ms)
{
    (void) ms;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuPulse(int hand, float amplitude, unsigned int ms)
{
    (void) hand; (void) amplitude; (void) ms;
    return M64ERR_UNSUPPORTED;
}

EXPORT m64p_error CALL VR_MenuSetCapture(int on)
{
    (void) on;
    return M64ERR_UNSUPPORTED;
}
