/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus - dbg_breakpoints.c                                       *
 *   Mupen64Plus homepage: https://mupen64plus.org/                        *
 *   Copyright (C) 2008 DarkJeztr HyperHacker                              *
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

#include <stdio.h>
#include <string.h>

#include "agent/agent.h"
#include "api/callbacks.h"
#include "api/m64p_agent.h"
#include "api/m64p_types.h"
#include "dbg_breakpoints.h"
#include "dbg_debugger.h"
#include "device/device.h"
#include "device/memory/memory.h"
#include "main/main.h"

#ifdef DBG

int g_NumBreakpoints=0;
m64p_breakpoint g_Breakpoints[BREAKPOINTS_MAX_NUMBER];
struct dbg_breakpoint_extra g_BreakpointExtras[BREAKPOINTS_MAX_NUMBER];
uint8_t g_dbg_exec_pages[0x100000 / 8];

static int l_next_id = 1;

/* Marks the pages of the enabled execution breakpoints. */
static void update_exec_pages(void)
{
    int i;

    memset(g_dbg_exec_pages, 0, sizeof(g_dbg_exec_pages));
    for (i = 0; i < g_NumBreakpoints; i++)
    {
        const m64p_breakpoint *bp = &g_Breakpoints[i];
        uint32_t page, last;

        if ((bp->flags & (M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_EXEC)) != (M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_EXEC))
            continue;
        if (bp->endaddr < bp->address)
        {
            /* wraps around: every page */
            memset(g_dbg_exec_pages, 0xFF, sizeof(g_dbg_exec_pages));
            return;
        }
        last = bp->endaddr >> 12;
        for (page = bp->address >> 12; ; page++)
        {
            g_dbg_exec_pages[page >> 3] |= (uint8_t)(1u << (page & 7));
            if (page == last)
                break;
        }
    }
}

int add_breakpoint(struct memory* mem, uint32_t address)
{
    m64p_breakpoint bp;

    bp.address = address;
    bp.endaddr = address;
    bp.flags = M64P_BKP_FLAG_EXEC | M64P_BKP_FLAG_ENABLED;
    return add_breakpoint_struct(mem, &bp);
}

int add_breakpoint_struct(struct memory* mem, m64p_breakpoint *newbp)
{
    int bpt = g_NumBreakpoints;

    if (bpt == BREAKPOINTS_MAX_NUMBER) {
        DebugMessage(M64MSG_ERROR, "BREAKPOINTS_MAX_NUMBER have been reached.");
        return -1;
    }

    memcpy(&g_Breakpoints[bpt], newbp, sizeof(m64p_breakpoint));
    memset(&g_BreakpointExtras[bpt], 0, sizeof(g_BreakpointExtras[bpt]));
    g_BreakpointExtras[bpt].id = l_next_id++;
    /* counted before it is enabled, for the page filter; enable_breakpoint's
     * searches skip it until then */
    g_NumBreakpoints++;

    if (BPT_CHECK_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED)) {
        BPT_CLEAR_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED);
        enable_breakpoint(mem, bpt);
    }

    return bpt;
}

int dbg_add_breakpoint(struct memory* mem, m64p_breakpoint* bp, const struct dbg_breakpoint_extra* extra)
{
    int bpt = add_breakpoint_struct(mem, bp);
    int id;

    if (bpt == -1)
        return -1;
    id = g_BreakpointExtras[bpt].id;
    g_BreakpointExtras[bpt] = *extra;
    g_BreakpointExtras[bpt].id = id;
    g_BreakpointExtras[bpt].hits = 0;
    return bpt;
}

int dbg_find_breakpoint(int id)
{
    int i;

    for (i = 0; i < g_NumBreakpoints; i++)
        if (g_BreakpointExtras[i].id == id)
            return i;
    return -1;
}

void enable_breakpoint(struct memory* mem, int bpt)
{
    m64p_breakpoint *curBpt = g_Breakpoints + bpt;
    uint64_t bptAddr;

    if (BPT_CHECK_FLAG((*curBpt), M64P_BKP_FLAG_READ)) {
        for (bptAddr = curBpt->address; bptAddr <= (curBpt->endaddr | 0xFFFF); bptAddr+=0x10000)
            if (lookup_breakpoint((uint32_t) bptAddr & 0xFFFF0000, 0x10000, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_READ) == -1)
                activate_memory_break_read(mem, (uint32_t) bptAddr);
    }

    if (BPT_CHECK_FLAG((*curBpt), M64P_BKP_FLAG_WRITE)) {
        for (bptAddr = curBpt->address; bptAddr <= (curBpt->endaddr | 0xFFFF); bptAddr+=0x10000)
            if (lookup_breakpoint((uint32_t) bptAddr & 0xFFFF0000, 0x10000, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_WRITE) == -1)
                activate_memory_break_write(mem, (uint32_t) bptAddr);
    }

    BPT_SET_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED);
    update_exec_pages();
}

void disable_breakpoint(struct memory* mem, int bpt)
{
    m64p_breakpoint *curBpt = g_Breakpoints + bpt;
    uint64_t bptAddr;

    BPT_CLEAR_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED);

    if (BPT_CHECK_FLAG((*curBpt), M64P_BKP_FLAG_READ)) {
        for (bptAddr = curBpt->address; bptAddr <= ((unsigned long)(curBpt->endaddr | 0xFFFF)); bptAddr+=0x10000)
            if (lookup_breakpoint((uint32_t) bptAddr & 0xFFFF0000, 0x10000, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_READ) == -1)
                deactivate_memory_break_read(mem, (uint32_t) bptAddr);
    }

    if (BPT_CHECK_FLAG((*curBpt), M64P_BKP_FLAG_WRITE)) {
        for (bptAddr = curBpt->address; bptAddr <= ((unsigned long)(curBpt->endaddr | 0xFFFF)); bptAddr+=0x10000)
            if (lookup_breakpoint((uint32_t) bptAddr & 0xFFFF0000, 0x10000, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_WRITE) == -1)
                deactivate_memory_break_write(mem, (uint32_t) bptAddr);
    }

    BPT_CLEAR_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED);
    update_exec_pages();
}

void remove_breakpoint_by_num(struct memory* mem, int bpt)
{
    int curBpt;

    if (BPT_CHECK_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED))
        disable_breakpoint(mem, bpt);

    for (curBpt=bpt+1; curBpt<g_NumBreakpoints; curBpt++)
    {
        g_Breakpoints[curBpt-1]=g_Breakpoints[curBpt];
        g_BreakpointExtras[curBpt-1]=g_BreakpointExtras[curBpt];
    }

    g_NumBreakpoints--;
    update_exec_pages();
}

void remove_breakpoint_by_address(struct memory* mem, uint32_t address)
{
    int bpt = lookup_breakpoint(address, 1, 0);
    if (bpt == -1)
    {
        DebugMessage(M64MSG_ERROR, "Tried to remove Nonexistant breakpoint %x!", address);
    }
    else
        remove_breakpoint_by_num(mem, bpt);
}

void replace_breakpoint_num(struct memory* mem, int bpt, m64p_breakpoint *copyofnew)
{
    if (BPT_CHECK_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED))
        disable_breakpoint(mem, bpt);

    memcpy(&g_Breakpoints[bpt], copyofnew, sizeof(m64p_breakpoint));
    g_BreakpointExtras[bpt].hits = 0;

    if (BPT_CHECK_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED)) {
        BPT_CLEAR_FLAG(g_Breakpoints[bpt], M64P_BKP_FLAG_ENABLED);
        enable_breakpoint(mem, bpt);
    }
    update_exec_pages();
}

static int overlaps(const m64p_breakpoint *bp, uint32_t address, uint64_t endaddr)
{
    if (bp->endaddr < bp->address)
        return (endaddr >= bp->address) || (address <= bp->endaddr);
    return (endaddr >= bp->address) && (address <= bp->endaddr);
}

int lookup_breakpoint(uint32_t address, uint32_t size, uint32_t flags)
{
    int i;
    uint64_t endaddr = ((uint64_t)address) + ((uint64_t)size) - 1;

    for( i=0; i < g_NumBreakpoints; i++)
    {
        if((g_Breakpoints[i].flags & flags) == flags && overlaps(&g_Breakpoints[i], address, endaddr))
            return i;
    }
    return -1;
}

int check_breakpoints(uint32_t address)
{
    return lookup_breakpoint(address, 1, M64P_BKP_FLAG_ENABLED | M64P_BKP_FLAG_EXEC);
}

int dbg_breakpoint_condition(int bpt, uint32_t value)
{
    const struct dbg_breakpoint_extra *x = &g_BreakpointExtras[bpt];
    uint32_t a;
    const uint32_t b = x->cond_value;

    if (x->cond == M64P_AGENT_COND_NONE)
        return 1;
    if (x->cond_reg == M64P_AGENT_REG_VALUE)
        a = value;
    else if (x->cond_reg >= 0 && x->cond_reg < 32)
        a = (uint32_t) r4300_regs(&g_dev.r4300)[x->cond_reg];
    else
        return 1;

    switch (x->cond)
    {
    case M64P_AGENT_COND_EQ:  return a == b;
    case M64P_AGENT_COND_NE:  return a != b;
    case M64P_AGENT_COND_LT:  return (int32_t) a <  (int32_t) b;
    case M64P_AGENT_COND_LE:  return (int32_t) a <= (int32_t) b;
    case M64P_AGENT_COND_GT:  return (int32_t) a >  (int32_t) b;
    case M64P_AGENT_COND_GE:  return (int32_t) a >= (int32_t) b;
    case M64P_AGENT_COND_LTU: return a <  b;
    case M64P_AGENT_COND_LEU: return a <= b;
    case M64P_AGENT_COND_GTU: return a >  b;
    case M64P_AGENT_COND_GEU: return a >= b;
    case M64P_AGENT_COND_AND: return (a & b) != 0;
    default:                  return 1;
    }
}

int dbg_breakpoints_hit(uint32_t pc, uint32_t flag, uint32_t address, uint32_t size, uint32_t value)
{
    const uint64_t endaddr = ((uint64_t)address) + size - 1;
    const uint32_t flags = M64P_BKP_FLAG_ENABLED | flag;
    int i, stop = 0;

    for (i = 0; i < g_NumBreakpoints; i++)
    {
        struct dbg_breakpoint_extra *x = &g_BreakpointExtras[i];

        if ((g_Breakpoints[i].flags & flags) != flags || !overlaps(&g_Breakpoints[i], address, endaddr))
            continue;
        if (!x->agent)
        {
            /* a debugger frontend's: it stops, as it always did */
            if (BPT_CHECK_FLAG(g_Breakpoints[i], M64P_BKP_FLAG_LOG))
                log_breakpoint(pc, flag, address);
            stop = 1;
            continue;
        }
        if (x->agent_flags & M64P_AGENT_BP_RETURN)
        {
            /* the result is ready after the delay slot */
            agent_debug_return(x->id, pc);
            continue;
        }
        if (!dbg_breakpoint_condition(i, value))
            continue;
        x->hits++;
        if (agent_debug_hit(x->id, flag, pc, address, value, size, !(x->agent_flags & M64P_AGENT_BP_TRACE)))
            stop = 1;
    }
    return stop;
}

int check_breakpoints_on_mem_access(uint32_t pc, uint32_t address, uint32_t size, uint32_t flags, uint32_t value)
{
    //This function handles memory read/write breakpoints. size specifies the address
    //range to check, flags specifies the flags that all need to be set.
    //It automatically stops and updates the debugger on hit, so the memory access
    //functions only need to call it and can discard the result (1 when it stopped).
    if (g_dbg_runstate == M64P_DBG_RUNSTATE_RUNNING
        && dbg_breakpoints_hit(pc, flags & (M64P_BKP_FLAG_READ | M64P_BKP_FLAG_WRITE), address, size, value))
    {
        breakpointAccessed = address;
        breakpointFlag = flags;
        g_dbg_runstate = M64P_DBG_RUNSTATE_PAUSED;
        update_debugger(pc);
        return 1;
    }
    return 0;
}

int log_breakpoint(uint32_t PC, uint32_t Flag, uint32_t Access)
{
    char msg[32];
    if (Flag & M64P_BKP_FLAG_READ)
        sprintf(msg, "0x%08X read 0x%08X", PC, Access);
    else if (Flag & M64P_BKP_FLAG_WRITE)
        sprintf(msg, "0x%08X wrote 0x%08X", PC, Access);
    else
        sprintf(msg, "0x%08X executed", PC);
    DebugMessage(M64MSG_INFO, "BPT: %s", msg);
    return 0;
}

#endif
