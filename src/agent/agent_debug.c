/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - agent/agent_debug.c                                *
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

/* The agent's debugger (api/m64p_agent.h): breakpoints in the core's own
 * list (debugger/dbg_breakpoints.c), the hits they record, the stops, the
 * registers and the call profile. Without DEBUGGER=1 every function returns
 * M64ERR_UNSUPPORTED. */

#define M64P_CORE_PROTOTYPES 1
#ifdef USE_SDL3
#include <SDL3/SDL.h>
typedef SDL_Mutex agent_debug_mutex;
#else
#include <SDL.h>
typedef SDL_mutex agent_debug_mutex;
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api/m64p_agent.h"
#include "api/m64p_types.h"
#include "device/device.h"
#include "device/r4300/cp0.h"
#include "device/r4300/cp1.h"
#include "device/r4300/r4300_core.h"
#include "main/main.h"
#include "osal/preproc.h"

#include "agent.h"

#ifdef DBG

#include "debugger/dbg_breakpoints.h"
#include "debugger/dbg_debugger.h"
#include "debugger/dbg_decoder.h"

static int l_enabled = 0;

/* The recorded hits: a ring of the last HIT_CAPACITY. Emulation thread. */
#define HIT_CAPACITY 32768u
static m64p_agent_hit *l_hits = NULL;
static uint64_t l_hit_count = 0;

/* The stop, read from any thread under l_state_lock. */
static agent_debug_mutex *l_state_lock = NULL;
static m64p_agent_debug_state l_state;
/* The breakpoint that will be the reason of the next stop; id -1 none. */
static struct {
    int id;
    uint32_t kind, address, value, size;
} l_reason = { -1, 0, 0, 0, 0 };

/* The pending return: its hit waits for the end of the delay slot. */
int g_dbg_return_pending = 0;
static int l_return_id = 0;
static uint32_t l_return_pc = 0;

/* The call profile: (target, site) -> count, open addressing. */
#define CALL_CAPACITY 16384u
#define CALL_PROBES 64u
int g_dbg_profiling = 0;
static m64p_agent_call *l_calls = NULL;
static uint64_t l_calls_lost = 0;

static uint32_t kind_flags(uint32_t bkp_flag)
{
    uint32_t kind = 0;
    if (bkp_flag & M64P_BKP_FLAG_EXEC)  kind |= M64P_AGENT_BP_EXEC;
    if (bkp_flag & M64P_BKP_FLAG_READ)  kind |= M64P_AGENT_BP_READ;
    if (bkp_flag & M64P_BKP_FLAG_WRITE) kind |= M64P_AGENT_BP_WRITE;
    return kind;
}

static uint32_t f0_bits(void)
{
    uint32_t bits;
    memcpy(&bits, r4300_cp1_regs_simple(&g_dev.r4300.cp1)[0], sizeof(bits));
    return bits;
}

static void record(int id, uint32_t kind, uint32_t pc, uint32_t address, uint32_t value, uint32_t size)
{
    const int64_t *gpr = r4300_regs(&g_dev.r4300);
    m64p_agent_hit *hit;

    if (l_hits == NULL)
        return;
    hit = &l_hits[l_hit_count % HIT_CAPACITY];
    hit->number = ++l_hit_count;
    hit->id = id;
    hit->kind = kind;
    hit->pc = pc;
    hit->ra = (uint32_t) gpr[31];
    hit->sp = (uint32_t) gpr[29];
    hit->a[0] = (uint32_t) gpr[4];
    hit->a[1] = (uint32_t) gpr[5];
    hit->a[2] = (uint32_t) gpr[6];
    hit->a[3] = (uint32_t) gpr[7];
    hit->v0 = (uint32_t) gpr[2];
    hit->f0 = f0_bits();
    hit->address = address;
    hit->value = value;
    hit->access_size = size;
    hit->vi = agent_vi_count();
}

int agent_debug_hit(int id, uint32_t kind, uint32_t pc, uint32_t address, uint32_t value, uint32_t size, int stop)
{
    const uint32_t agent_kind = kind_flags(kind);
    const int memory = (agent_kind & (M64P_AGENT_BP_READ | M64P_AGENT_BP_WRITE)) != 0;

    record(id, agent_kind, pc, memory ? address : 0, memory ? value : 0, memory ? size : 0);
    if (stop)
    {
        l_reason.id = id;
        l_reason.kind = agent_kind;
        l_reason.address = memory ? address : 0;
        l_reason.value = memory ? value : 0;
        l_reason.size = memory ? size : 0;
    }
    return stop;
}

void agent_debug_return(int id, uint32_t pc)
{
    g_dbg_return_pending = 1;
    l_return_id = id;
    l_return_pc = pc;
}

int agent_debug_return_done(void)
{
    const int bpt = dbg_find_breakpoint(l_return_id);
    int stop;

    g_dbg_return_pending = 0;
    if (bpt == -1 || !dbg_breakpoint_condition(bpt, 0))
        return 0;
    g_BreakpointExtras[bpt].hits++;
    stop = !(g_BreakpointExtras[bpt].agent_flags & M64P_AGENT_BP_TRACE);
    record(l_return_id, M64P_AGENT_BP_EXEC | M64P_AGENT_BP_RETURN, l_return_pc, 0, 0, 0);
    if (stop)
    {
        l_reason.id = l_return_id;
        l_reason.kind = M64P_AGENT_BP_EXEC | M64P_AGENT_BP_RETURN;
        l_reason.address = l_reason.value = l_reason.size = 0;
    }
    return stop;
}

static void lock_state(void)
{
    if (l_state_lock != NULL)
        SDL_LockMutex(l_state_lock);
}

static void unlock_state(void)
{
    if (l_state_lock != NULL)
        SDL_UnlockMutex(l_state_lock);
}

void agent_debug_stopped(uint32_t pc)
{
    lock_state();
    l_state.stopped = 1;
    l_state.stops++;
    l_state.id = l_reason.id;
    l_state.kind = l_reason.id != -1 ? l_reason.kind : 0;
    l_state.pc = pc;
    l_state.delay_slot = g_dev.r4300.delay_slot;
    l_state.address = l_reason.address;
    l_state.value = l_reason.value;
    l_state.access_size = l_reason.size;
    unlock_state();
    l_reason.id = -1;
}

void agent_debug_resumed(void)
{
    lock_state();
    l_state.stopped = 0;
    unlock_state();
}

void dbg_profile_call(uint32_t site, uint32_t target)
{
    uint32_t i, slot;

    if (l_calls == NULL)
        return;
    slot = (target * UINT32_C(2654435761)) ^ (site * UINT32_C(40503));
    slot ^= slot >> 15;
    for (i = 0; i < CALL_PROBES; i++)
    {
        m64p_agent_call *call = &l_calls[(slot + i) & (CALL_CAPACITY - 1)];
        if (call->count == 0)
        {
            call->target = target;
            call->site = site;
            call->count = 1;
            return;
        }
        if (call->target == target && call->site == site)
        {
            call->count++;
            return;
        }
    }
    l_calls_lost++;
}

static int remove_agent_breakpoints(int id)
{
    int i, found = 0;

    for (i = g_NumBreakpoints - 1; i >= 0; i--)
    {
        if (g_BreakpointExtras[i].agent && (id == -1 || g_BreakpointExtras[i].id == id))
        {
            remove_breakpoint_by_num(&g_dev.mem, i);
            found = 1;
        }
    }
    return found;
}

static void debug_off(void)
{
    remove_agent_breakpoints(-1);
    g_dbg_return_pending = 0;
    g_dbg_profiling = 0;
    free(l_calls);
    l_calls = NULL;
    l_calls_lost = 0;
    free(l_hits);
    l_hits = NULL;
    l_hit_count = 0;
    l_reason.id = -1;
    l_enabled = 0;
    /* lets a stopped game go on, unless a debugger frontend has it */
    dbg_agent_stop();
}

void agent_debug_end(void)
{
    if (l_enabled)
        debug_off();
    lock_state();
    l_state.stopped = 0;
    unlock_state();
}

#define REQUIRE_TICK() \
    if (!g_EmulatorRunning || !agent_in_tick()) return M64ERR_INVALID_STATE
#define REQUIRE_ENABLED() \
    REQUIRE_TICK(); \
    if (!l_enabled) return M64ERR_INVALID_STATE

EXPORT m64p_error CALL Agent_DebugEnable(int enable)
{
    REQUIRE_TICK();
    if (!enable)
    {
        if (l_enabled)
            debug_off();
        return M64ERR_SUCCESS;
    }
    if (l_enabled)
        return M64ERR_SUCCESS;
    if (l_state_lock == NULL)
        l_state_lock = SDL_CreateMutex();
    if (l_state_lock == NULL)
        return M64ERR_NO_MEMORY;
    l_hits = (m64p_agent_hit *) malloc(HIT_CAPACITY * sizeof(m64p_agent_hit));
    if (l_hits == NULL)
        return M64ERR_NO_MEMORY;
    l_hit_count = 0;
    if (!dbg_agent_start())
    {
        free(l_hits);
        l_hits = NULL;
        return M64ERR_SYSTEM_FAIL;
    }
    l_reason.id = -1;
    l_enabled = 1;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugAddBreakpoint(m64p_agent_breakpoint *bp)
{
    const uint32_t kinds = M64P_AGENT_BP_EXEC | M64P_AGENT_BP_READ | M64P_AGENT_BP_WRITE;
    const uint32_t known = kinds | M64P_AGENT_BP_TRACE | M64P_AGENT_BP_RETURN;
    m64p_breakpoint core_bp;
    struct dbg_breakpoint_extra extra;
    int bpt;

    REQUIRE_ENABLED();
    if (bp == NULL || bp->size < sizeof(m64p_agent_breakpoint))
        return M64ERR_INPUT_ASSERT;
    if ((bp->flags & ~known) != 0 || (bp->flags & kinds) == 0
        || ((bp->flags & M64P_AGENT_BP_EXEC) && (bp->flags & (M64P_AGENT_BP_READ | M64P_AGENT_BP_WRITE)))
        || ((bp->flags & M64P_AGENT_BP_RETURN) && !(bp->flags & M64P_AGENT_BP_EXEC))
        || bp->end_address < bp->address
        || bp->cond < M64P_AGENT_COND_NONE || bp->cond > M64P_AGENT_COND_AND
        || (bp->cond != M64P_AGENT_COND_NONE
            && (bp->cond_reg < 0 || bp->cond_reg > M64P_AGENT_REG_VALUE
                || (bp->cond_reg == M64P_AGENT_REG_VALUE && (bp->flags & M64P_AGENT_BP_EXEC)))))
        return M64ERR_INPUT_INVALID;

    core_bp.address = bp->address;
    core_bp.endaddr = bp->end_address;
    core_bp.flags = M64P_BKP_FLAG_ENABLED;
    if (bp->flags & M64P_AGENT_BP_EXEC)  core_bp.flags |= M64P_BKP_FLAG_EXEC;
    if (bp->flags & M64P_AGENT_BP_READ)  core_bp.flags |= M64P_BKP_FLAG_READ;
    if (bp->flags & M64P_AGENT_BP_WRITE) core_bp.flags |= M64P_BKP_FLAG_WRITE;

    memset(&extra, 0, sizeof(extra));
    extra.agent = 1;
    extra.agent_flags = bp->flags & (M64P_AGENT_BP_TRACE | M64P_AGENT_BP_RETURN);
    extra.cond = bp->cond;
    extra.cond_reg = bp->cond_reg;
    extra.cond_value = bp->cond_value;

    bpt = dbg_add_breakpoint(&g_dev.mem, &core_bp, &extra);
    if (bpt == -1)
        return M64ERR_NO_MEMORY;
    bp->id = g_BreakpointExtras[bpt].id;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugRemoveBreakpoint(int id)
{
    REQUIRE_ENABLED();
    if (!remove_agent_breakpoints(id) && id != -1)
        return M64ERR_INPUT_NOT_FOUND;
    if (g_dbg_return_pending && dbg_find_breakpoint(l_return_id) == -1)
        g_dbg_return_pending = 0;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugListBreakpoints(m64p_agent_breakpoint *list, unsigned int max, unsigned int *count)
{
    unsigned int i;

    REQUIRE_TICK();
    if (count == NULL || (max > 0 && (list == NULL || list[0].size < sizeof(m64p_agent_breakpoint))))
        return M64ERR_INPUT_ASSERT;
    *count = (unsigned int) g_NumBreakpoints;
    for (i = 0; i < max && i < (unsigned int) g_NumBreakpoints; i++)
    {
        const m64p_breakpoint *bp = &g_Breakpoints[i];
        const struct dbg_breakpoint_extra *x = &g_BreakpointExtras[i];
        m64p_agent_breakpoint *out = &list[i];

        memset(out, 0, sizeof(*out));
        out->size = sizeof(*out);
        out->id = x->id;
        out->flags = kind_flags(bp->flags) | (x->agent ? x->agent_flags : 0);
        out->address = bp->address;
        out->end_address = bp->endaddr;
        out->cond = x->cond;
        out->cond_reg = x->cond_reg;
        out->cond_value = x->cond_value;
        out->enabled = BPT_CHECK_FLAG((*bp), M64P_BKP_FLAG_ENABLED);
        out->agent = x->agent;
        out->hits = x->hits;
    }
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugReadHits(uint64_t first, m64p_agent_hit *hits, unsigned int max, unsigned int *count)
{
    uint64_t oldest, number;
    unsigned int n = 0;

    REQUIRE_ENABLED();
    if (count == NULL || (max > 0 && hits == NULL))
        return M64ERR_INPUT_ASSERT;
    oldest = l_hit_count > HIT_CAPACITY ? l_hit_count - HIT_CAPACITY + 1 : 1;
    number = first > oldest ? first : oldest;
    for (; n < max && number <= l_hit_count; number++, n++)
        hits[n] = l_hits[(number - 1) % HIT_CAPACITY];
    *count = n;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugGetState(m64p_agent_debug_state *state)
{
    if (state == NULL || state->size < sizeof(m64p_agent_debug_state))
        return M64ERR_INPUT_ASSERT;
    lock_state();
    *state = l_state;
    unlock_state();
    state->size = sizeof(m64p_agent_debug_state);
    state->enabled = l_enabled;
    state->active = g_DebuggerActive;
    state->hits = l_hit_count;
    state->profiling = g_dbg_profiling;
    if (!g_EmulatorRunning)
        state->stopped = 0;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugContinue(int steps)
{
    int stopped;

    if (!g_EmulatorRunning || steps < 0)
        return steps < 0 ? M64ERR_INPUT_INVALID : M64ERR_INVALID_STATE;
    lock_state();
    stopped = l_state.stopped;
    unlock_state();
    if (!stopped)
        return M64ERR_INVALID_STATE;
    dbg_continue(steps);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugBreak(void)
{
    if (!g_EmulatorRunning || !l_enabled)
        return M64ERR_INVALID_STATE;
    dbg_break();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugGetRegisters(m64p_agent_registers *regs)
{
    struct r4300_core *r4300 = &g_dev.r4300;
    const int64_t *gpr;
    const uint32_t *cp0;
    float **singles;
    double **doubles;
    int i;

    REQUIRE_TICK();
    if (regs == NULL || regs->size < sizeof(m64p_agent_registers))
        return M64ERR_INPUT_ASSERT;
    gpr = r4300_regs(r4300);
    cp0 = r4300_cp0_regs(&r4300->cp0);
    singles = r4300_cp1_regs_simple(&r4300->cp1);
    doubles = r4300_cp1_regs_double(&r4300->cp1);

    regs->pc = *r4300_pc(r4300);
    regs->delay_slot = r4300->delay_slot;
    for (i = 0; i < 32; i++)
    {
        regs->gpr[i] = (uint64_t) gpr[i];
        regs->cp0[i] = cp0[i];
        memcpy(&regs->fpr_single[i], singles[i], sizeof(regs->fpr_single[i]));
        memcpy(&regs->fpr_double[i], doubles[i], sizeof(regs->fpr_double[i]));
    }
    regs->hi = (uint64_t) *r4300_mult_hi(r4300);
    regs->lo = (uint64_t) *r4300_mult_lo(r4300);
    regs->fcr31 = *r4300_cp1_fcr31(&r4300->cp1);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugSetRegister(int reg, uint64_t value)
{
    struct r4300_core *r4300 = &g_dev.r4300;
    m64p_agent_debug_state state;

    REQUIRE_ENABLED();
    lock_state();
    state = l_state;
    unlock_state();
    if (!state.stopped)
        return M64ERR_INVALID_STATE;

    if (reg >= 1 && reg < 32)
        r4300_regs(r4300)[reg] = (int64_t) value;
    else if (reg == M64P_AGENT_REG_PC)
    {
        if (get_r4300_emumode(r4300) != EMUMODE_PURE_INTERPRETER || state.delay_slot
            || (state.kind & (M64P_AGENT_BP_READ | M64P_AGENT_BP_WRITE)) != 0 || (value & 3) != 0)
            return M64ERR_INVALID_STATE;
        *r4300_pc(r4300) = (uint32_t) value;
        lock_state();
        l_state.pc = (uint32_t) value;
        unlock_state();
    }
    else if (reg == M64P_AGENT_REG_HI)
        *r4300_mult_hi(r4300) = (int64_t) value;
    else if (reg == M64P_AGENT_REG_LO)
        *r4300_mult_lo(r4300) = (int64_t) value;
    else if (reg >= M64P_AGENT_REG_FPR_SINGLE && reg < M64P_AGENT_REG_FPR_SINGLE + 32)
    {
        const uint32_t bits = (uint32_t) value;
        memcpy(r4300_cp1_regs_simple(&r4300->cp1)[reg - M64P_AGENT_REG_FPR_SINGLE], &bits, sizeof(bits));
    }
    else if (reg >= M64P_AGENT_REG_FPR_DOUBLE && reg < M64P_AGENT_REG_FPR_DOUBLE + 32)
        memcpy(r4300_cp1_regs_double(&r4300->cp1)[reg - M64P_AGENT_REG_FPR_DOUBLE], &value, sizeof(value));
    else
        return M64ERR_INPUT_INVALID;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugProfile(int on)
{
    REQUIRE_ENABLED();
    if (!on)
    {
        g_dbg_profiling = 0;
        return M64ERR_SUCCESS;
    }
    if (l_calls == NULL)
        l_calls = (m64p_agent_call *) malloc(CALL_CAPACITY * sizeof(m64p_agent_call));
    if (l_calls == NULL)
        return M64ERR_NO_MEMORY;
    memset(l_calls, 0, CALL_CAPACITY * sizeof(m64p_agent_call));
    l_calls_lost = 0;
    g_dbg_profiling = 1;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugReadProfile(m64p_agent_call *calls, unsigned int max, unsigned int *count, uint64_t *lost)
{
    unsigned int i, n = 0, used = 0;

    REQUIRE_ENABLED();
    if (count == NULL || (max > 0 && calls == NULL))
        return M64ERR_INPUT_ASSERT;
    for (i = 0; l_calls != NULL && i < CALL_CAPACITY; i++)
    {
        if (l_calls[i].count == 0)
            continue;
        used++;
        if (n < max)
            calls[n++] = l_calls[i];
    }
    *count = used;
    if (lost != NULL)
        *lost = l_calls_lost;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_DebugDisassemble(uint32_t instruction, uint32_t pc, char *text, size_t size)
{
    /* the decoder's own buffer is 128 bytes */
    char op[128], args[128];

    if (text == NULL || size == 0)
        return M64ERR_INPUT_ASSERT;
    r4300_decode_op(instruction, op, args, pc);
    if (args[0] != '\0')
        snprintf(text, size, "%s %s", op, args);
    else
        snprintf(text, size, "%s", op);
    return M64ERR_SUCCESS;
}

#else /* DBG */

int agent_debug_hit(int id, uint32_t kind, uint32_t pc, uint32_t address, uint32_t value, uint32_t size, int stop)
{
    return stop;
}
void agent_debug_return(int id, uint32_t pc) { }
int agent_debug_return_done(void) { return 0; }
void agent_debug_stopped(uint32_t pc) { }
void agent_debug_resumed(void) { }
void agent_debug_end(void) { }

EXPORT m64p_error CALL Agent_DebugEnable(int enable) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugAddBreakpoint(m64p_agent_breakpoint *bp) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugRemoveBreakpoint(int id) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugListBreakpoints(m64p_agent_breakpoint *list, unsigned int max, unsigned int *count) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugReadHits(uint64_t first, m64p_agent_hit *hits, unsigned int max, unsigned int *count) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugGetState(m64p_agent_debug_state *state) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugContinue(int steps) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugBreak(void) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugGetRegisters(m64p_agent_registers *regs) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugSetRegister(int reg, uint64_t value) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugProfile(int on) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugReadProfile(m64p_agent_call *calls, unsigned int max, unsigned int *count, uint64_t *lost) { return M64ERR_UNSUPPORTED; }
EXPORT m64p_error CALL Agent_DebugDisassemble(uint32_t instruction, uint32_t pc, char *text, size_t size) { return M64ERR_UNSUPPORTED; }

#endif /* DBG */
