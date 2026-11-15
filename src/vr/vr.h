/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr.h                                            *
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

/* Hooks the rest of the core calls into the OpenXR host. Without M64P_VR they
 * compile to nothing, so builds without VR (including the MSVC project) need no
 * VR sources at all. */

#if !defined(M64P_VR_VR_H)
#define M64P_VR_VR_H

#include "osal/preproc.h"

#ifdef M64P_VR

/* CoreStartup: creates the [VR] config section and its defaults. */
void vr_set_core_defaults(void);
/* CoreShutdown: destroys any session, the instance, and unloads the OpenXR loader. */
void vr_core_shutdown(void);
/* 1 when [VR] Enabled is true. */
int vr_is_enabled(void);
/* new_vi, after the speed limiter: ends a frame the plugin did not submit, polls
 * events, then waits for and begins the next frame and locates its views. */
void vr_frame_tick(int speed_limited);
/* pause_loop: keeps the session alive with the last submitted images. Returns 1
 * when it was paced by the runtime, 0 when the caller should sleep. */
int vr_idle_frame(void);
/* VidExt_Quit: safety net in case the plugin did not call VR_Shutdown. */
void vr_on_video_quit(void);

#else

static osal_inline void vr_set_core_defaults(void) {}
static osal_inline void vr_core_shutdown(void) {}
static osal_inline int vr_is_enabled(void) { return 0; }
static osal_inline void vr_frame_tick(int speed_limited) { (void)speed_limited; }
static osal_inline int vr_idle_frame(void) { return 0; }
static osal_inline void vr_on_video_quit(void) {}

#endif

#endif /* #define M64P_VR_VR_H */
