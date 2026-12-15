/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus - debugger.c                                              *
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

#ifdef USE_SDL3
#include <SDL3/SDL.h>
typedef SDL_Semaphore dbg_semaphore;
#define dbg_semaphore_trywait(s) SDL_TryWaitSemaphore(s)
#define dbg_semaphore_post SDL_SignalSemaphore
#else
#include <SDL.h>
typedef SDL_sem dbg_semaphore;
#define dbg_semaphore_trywait(s) (SDL_SemTryWait(s) == 0)
#define dbg_semaphore_post SDL_SemPost
#endif

#include "agent/agent.h"
#include "api/callbacks.h"
#include "api/debugger.h"
#include "dbg_breakpoints.h"
#include "dbg_debugger.h"
#include "dbg_memory.h"
#include "device/device.h"
#include "main/main.h"

#ifdef DBG

int g_DebuggerActive = 0;    // whether the debugger is enabled or not

m64p_dbg_runstate g_dbg_runstate;

// Holds the number of pending steps the debugger needs to perform.
static dbg_semaphore *sem_pending_steps;

uint32_t previousPC;

uint32_t breakpointAccessed;
uint32_t breakpointFlag;

// The agent turned the debugger on (dbg_agent_start), not a frontend.
static int l_agent_started = 0;

//]=-=-=-=-=-=-=-=-=-=-=[ Initialisation du Debugger ]=-=-=-=-=-=-=-=-=-=-=-=[

void init_debugger()
{
    if (!DebuggerCallbacksAreSet())
    {
        DebugMessage(M64MSG_WARNING, "Front-end debugger callbacks are not set, so debugger will remain disabled.");
        return;
    }
    
    g_DebuggerActive = 1;
    g_dbg_runstate = M64P_DBG_RUNSTATE_PAUSED;

    DebuggerCallback(DEBUG_UI_INIT, 0); /* call front-end to initialize user interface */

    init_host_disassembler();

    if (sem_pending_steps == NULL)
        sem_pending_steps = SDL_CreateSemaphore(0);
}

void destroy_debugger()
{
    SDL_DestroySemaphore(sem_pending_steps);
    sem_pending_steps = NULL;
    g_DebuggerActive = 0;
    l_agent_started = 0;
}

int dbg_agent_start(void)
{
    if (sem_pending_steps == NULL)
        sem_pending_steps = SDL_CreateSemaphore(0);
    if (sem_pending_steps == NULL)
        return 0;
    if (!g_DebuggerActive)
    {
        // steps left over from an earlier stop
        while (dbg_semaphore_trywait(sem_pending_steps))
            ;
        g_dbg_runstate = M64P_DBG_RUNSTATE_RUNNING;
        g_DebuggerActive = 1;
        l_agent_started = 1;
    }
    return 1;
}

void dbg_agent_stop(void)
{
    if (!l_agent_started)
        return;
    l_agent_started = 0;
    g_DebuggerActive = 0;
    if (g_dbg_runstate != M64P_DBG_RUNSTATE_RUNNING)
        dbg_continue(0);
}

//]=-=-=-=-=-=-=-=-=-=-=-=-=[ Mise-a-Jour Debugger ]=-=-=-=-=-=-=-=-=-=-=-=-=[

// Waits for a step call via the API (or the end of the emulation). The
// thread keeps the headset showing the last picture and calls the agent's
// tick meanwhile.
static void wait_for_step(uint32_t pc)
{
    int stopped = 0;

    while (!dbg_semaphore_trywait(sem_pending_steps))
    {
        if (*r4300_stop(&g_dev.r4300))
            break;
        if (!stopped)
        {
            agent_debug_stopped(pc);
            stopped = 1;
        }
        agent_break_idle();
    }
    if (stopped)
        agent_debug_resumed();
}

void update_debugger(uint32_t pc)
// Update debugger state and display.
// Should be called before each R4300 instruction
// Checks for breakpoint hits on PC
{
    if (g_dbg_return_pending && !g_dev.r4300.delay_slot && agent_debug_return_done()) {
        g_dbg_runstate = M64P_DBG_RUNSTATE_PAUSED;
        breakpointAccessed = 0;
        breakpointFlag = M64P_BKP_FLAG_EXEC;
    }

    if (g_dbg_runstate != M64P_DBG_RUNSTATE_PAUSED && DBG_EXEC_PAGE(pc)
        && dbg_breakpoints_hit(pc, M64P_BKP_FLAG_EXEC, pc, 1, 0)) {
        g_dbg_runstate = M64P_DBG_RUNSTATE_PAUSED;
        breakpointAccessed = 0;
        breakpointFlag = M64P_BKP_FLAG_EXEC;
    }

    if (g_dbg_runstate != M64P_DBG_RUNSTATE_RUNNING) {
        DebuggerCallback(DEBUG_UI_UPDATE, pc);  /* call front-end to notify user interface to update */
    }
    if (g_dbg_runstate == M64P_DBG_RUNSTATE_PAUSED) {
        wait_for_step(pc);
    }

    previousPC = pc;
}

void debugger_step()
{
    if (sem_pending_steps != NULL)
        dbg_semaphore_post(sem_pending_steps);
}

void dbg_continue(int steps)
{
    if (steps <= 0) {
        g_dbg_runstate = M64P_DBG_RUNSTATE_RUNNING;
        debugger_step();
    }
    else {
        while (steps-- > 0)
            debugger_step();
    }
}

void dbg_break(void)
{
    if (g_DebuggerActive)
        g_dbg_runstate = M64P_DBG_RUNSTATE_PAUSED;
}

#endif
