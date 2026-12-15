/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus - dbg_debugger.h                                              *
 *   Mupen64Plus homepage: https://mupen64plus.org/                        *
 *   Copyright (C) 2008 DarkJeztr                                          *
 *   Copyright (C) 2002 davFr                                              *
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

#ifndef __DBG_DEBUGGER_H__
#define __DBG_DEBUGGER_H__

#include "api/m64p_types.h"

extern int g_DebuggerActive;  /* True if the debugger is running */

extern m64p_dbg_runstate g_dbg_runstate;

extern uint32_t previousPC;

extern uint32_t breakpointAccessed;
extern uint32_t breakpointFlag;

void init_debugger(void);
void update_debugger(uint32_t pc);
void destroy_debugger(void);
void debugger_step(void);

/* The agent's debugger (agent/agent_debug.c). */

/* A return breakpoint waits for the end of its delay slot. */
extern int g_dbg_return_pending;
/* The call profile is on: the interpreter reports each call it makes. */
extern int g_dbg_profiling;
void dbg_profile_call(uint32_t site, uint32_t target);

/* Turns the debugger on without a frontend, the game running; 0 when it
 * can't. */
int dbg_agent_start(void);
/* Turns off what dbg_agent_start turned on; a stopped game goes on. */
void dbg_agent_stop(void);
/* A stopped game goes on: until a breakpoint (steps 0) or for `steps`
 * instructions. */
void dbg_continue(int steps);
/* Stops the game before its next instruction. */
void dbg_break(void);

#endif /* __DBG_DEBUGGER_H__ */

