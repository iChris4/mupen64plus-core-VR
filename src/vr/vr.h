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

#include <stdint.h>

#include "osal/preproc.h"

#ifdef M64P_VR

/* CoreStartup: creates the [VR] config section and its defaults. */
void vr_set_core_defaults(void);
/* CoreShutdown: destroys any session, the instance, and unloads the OpenXR loader. */
void vr_core_shutdown(void);
/* 1 when [VR] Enabled is true. */
int vr_is_enabled(void);
/* new_vi, after the speed limiter: cycles a headset frame if one is due (see
 * vr_session.c), holding emulation for at most a couple of milliseconds, not at
 * all without the speed limiter. */
void vr_frame_tick(int speed_limited);
/* The speed limiter's sleep: sleeps _ms, cycling headset frames as they come
 * due. Returns 0 when there is no session (the caller sleeps itself). */
int vr_pace_ms(double ms);
/* pause_loop: keeps the headset showing the last pictures. Returns 1 when it
 * slept, 0 when the caller should. */
int vr_idle_frame(void);
/* VidExt_Quit: safety net in case the plugin did not call VR_Shutdown. */
void vr_on_video_quit(void);
/* The input plugin's reading of controller _control_id (0 to 3), in the
 * BUTTONS layout: adds the VR controllers when they drive that controller
 * ([VR] ControllerPort) and returns 1, so it counts as plugged in. */
int vr_controller_merge(int control_id, uint32_t *input);
/* The game turned the rumble pak of controller _control_id on or off. */
void vr_controller_rumble(int control_id, int on);

#else

static osal_inline void vr_set_core_defaults(void) {}
static osal_inline void vr_core_shutdown(void) {}
static osal_inline int vr_is_enabled(void) { return 0; }
static osal_inline void vr_frame_tick(int speed_limited) { (void)speed_limited; }
static osal_inline int vr_pace_ms(double ms) { (void)ms; return 0; }
static osal_inline int vr_idle_frame(void) { return 0; }
static osal_inline void vr_on_video_quit(void) {}
static osal_inline int vr_controller_merge(int control_id, uint32_t *input) { (void)control_id; (void)input; return 0; }
static osal_inline void vr_controller_rumble(int control_id, int on) { (void)control_id; (void)on; }

#endif

#endif /* #define M64P_VR_VR_H */
