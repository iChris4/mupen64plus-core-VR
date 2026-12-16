/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - agent/agent.h                                      *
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

/* The core's side of the frontend's agent server (api/m64p_agent.h). All of
 * these run on the emulation thread. */

#if !defined(M64P_AGENT_AGENT_H)
#define M64P_AGENT_AGENT_H

#include <stdint.h>

/* After each vertical interrupt. */
void agent_vi(void);
/* Each iteration of the pause loop. */
void agent_paused(void);
/* The video plugin's render callback, before it presents a picture. */
void agent_before_swap(void);
/* Each frame the video plugin presents. */
void agent_new_frame(void);
/* The frontend's tick is running: functions for the emulation thread may be
 * called. */
int agent_in_tick(void);
/* The input plugin's reading of controller control_id (0 to 3), in the
 * BUTTONS layout, after the VR controllers': adds the agent's controller
 * (Agent_SetPad) and returns 1 when it plays that one, so it counts as
 * plugged in. */
int agent_controller_merge(int control_id, uint32_t *input);
/* Vertical interrupts so far. */
uint64_t agent_vi_count(void);
/* A savestate was loaded, or a reset asked for (any thread): counted in
 * Agent_GetCounters' loads. */
void agent_state_loaded(void);
/* A savestate was saved (emulation thread): counted in Agent_GetCounters'
 * saves. */
void agent_state_saved(void);
/* The input of controller control_id (0 to 3) for a controller command,
 * after agent_controller_merge: the frontend's input hook
 * (Agent_SetInputHook) may change the keys and whether it is plugged in. */
void agent_input(int control_id, uint32_t *keys, int *plugged);
/* One wait of the debugger's stop: a headset frame in VR (else 10 ms), then
 * the tick. */
void agent_break_idle(void);

/* The debugger's side (agent_debug.c, a core built with DEBUGGER=1). */

/* Agent breakpoint `id` (kind M64P_BKP_FLAG_EXEC, _READ or _WRITE) hit:
 * records it and, with stop, becomes the reason of the next stop. Returns
 * stop. */
int agent_debug_hit(int id, uint32_t kind, uint32_t pc, uint32_t address, uint32_t value, uint32_t size, int stop);
/* Return breakpoint `id` is at the jr at pc: its hit waits for the end of
 * the delay slot (agent_debug_return_done). */
void agent_debug_return(int id, uint32_t pc);
/* The delay slot is done: the pending return's hit. Returns 1 to stop. */
int agent_debug_return_done(void);
/* The game stopped at pc / goes on. */
void agent_debug_stopped(uint32_t pc);
void agent_debug_resumed(void);
/* The emulation ends. */
void agent_debug_end(void);

#endif
