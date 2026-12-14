/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - m64p_agent.h                                       *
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

/* Functions for a frontend's agent server: an MCP endpoint through which an
 * AI agent drives emulation and inspects the game. The frontend looks them up
 * by name from the core library handle; a core without them has no agent
 * support.
 *
 * The emulation thread (the thread that runs M64CMD_EXECUTE) owns the video
 * plugin's context and the emulated machine. The frontend reaches it with a
 * tick: a callback the core calls on that thread once per vertical interrupt
 * while the game runs, before the video plugin presents a picture, and about
 * every 10 ms (or every headset frame in VR) while the game is paused.
 * Functions marked "emulation thread" must be called from the tick. */

#if !defined(M64P_AGENT_H)
#define M64P_AGENT_H

#include <stdint.h>

#include "m64p_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where the core calls the tick (its point argument). */
typedef enum {
    M64P_AGENT_AFTER_VI = 0,    /* after a vertical interrupt */
    M64P_AGENT_PAUSED = 1,      /* in the pause loop */
    M64P_AGENT_BEFORE_SWAP = 2  /* the video plugin drew a picture and is
                                   about to present it (its render callback) */
} m64p_agent_point;

typedef void (*m64p_agent_tick)(void *context, int point);

/* Sets the tick, or removes it with NULL. Any thread. */
typedef m64p_error (*ptr_Agent_SetTick)(m64p_agent_tick tick, void *context);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetTick(m64p_agent_tick tick, void *context);
#endif

typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_counters), set by the caller */
    uint64_t vis;           /* vertical interrupts since the core started */
    uint64_t frames;        /* frames the video plugin presented (new_frame) */
} m64p_agent_counters;

/* Any thread. */
typedef m64p_error (*ptr_Agent_GetCounters)(m64p_agent_counters *counters);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_GetCounters(m64p_agent_counters *counters);
#endif

/* The picture in the emulator window, from the video plugin: 24-bit RGB,
 * rows bottom-up, width * 3 bytes each. With pixels NULL, only the size.
 * Emulation thread: at M64P_AGENT_BEFORE_SWAP the picture about to be
 * presented, at the other points the picture on screen. */
typedef m64p_error (*ptr_Agent_ReadScreen)(void *pixels, int *width, int *height);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadScreen(void *pixels, int *width, int *height);
#endif

#ifdef __cplusplus
}
#endif

#endif /* #define M64P_AGENT_H */
