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

#endif
