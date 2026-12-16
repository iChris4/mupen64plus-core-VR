/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - agent/agent.c                                      *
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

#define M64P_CORE_PROTOTYPES 1
#include <stddef.h>
#include <string.h>

#ifdef USE_SDL3
#include <SDL3/SDL.h>
typedef SDL_Mutex agent_mutex;
#else
#include <SDL.h>
typedef SDL_mutex agent_mutex;
#endif

#include "api/m64p_agent.h"
#include "api/m64p_types.h"
#include "device/device.h"
#include "device/r4300/r4300_core.h"
#include "main/main.h"
#include "main/rom.h"
#include "osal/preproc.h"
#include "plugin/plugin.h"
#include "vr/vr.h"

#include "agent.h"

/* The frontend sets the tick from its own threads: the callback and its
 * context change together under the lock, and the emulation thread calls
 * the callback under it, so a removed tick is never called afterwards. */
static agent_mutex *l_tick_lock = NULL;
static m64p_agent_tick l_tick = NULL;
static void *l_tick_context = NULL;
/* The point of the tick running now (emulation thread), -1 outside one. */
static int l_point = -1;

/* Written on the emulation thread, read from any thread. */
static agent_mutex *l_count_lock = NULL;
static uint64_t l_vis = 0;
static uint64_t l_frames = 0;
static uint64_t l_loads = 0;
static uint64_t l_saves = 0;

/* The input hook (Agent_SetInputHook) as the tick: set from any thread,
 * called on the emulation thread under its lock. */
static agent_mutex *l_input_lock = NULL;
static m64p_agent_input_hook l_input_hook = NULL;
static void *l_input_context = NULL;

/* The agent's N64 controllers (Agent_SetPad), under l_count_lock. */
#define AGENT_PADS 4
static int l_pad_active[AGENT_PADS];
static uint32_t l_pad_keys[AGENT_PADS];
/* BUTTONS: the 14 N64 buttons; bits 14 and 15 are the input plugin's pak
 * switches, then the stick */
#define AGENT_BUTTON_MASK 0x3FFFu
#define AGENT_STICK_MASK 0xFFFF0000u

/* The first Agent_SetTick happens before emulation starts, on the
 * frontend's thread; the locks are made then. */
static int make_locks(void)
{
    if (l_tick_lock == NULL)
        l_tick_lock = SDL_CreateMutex();
    if (l_count_lock == NULL)
        l_count_lock = SDL_CreateMutex();
    if (l_input_lock == NULL)
        l_input_lock = SDL_CreateMutex();
    return l_tick_lock != NULL && l_count_lock != NULL && l_input_lock != NULL;
}

static void count(uint64_t *counter)
{
    if (l_count_lock == NULL)
        return;
    SDL_LockMutex(l_count_lock);
    ++*counter;
    SDL_UnlockMutex(l_count_lock);
}

static void run_tick(int point)
{
    if (l_tick_lock == NULL)
        return;
    SDL_LockMutex(l_tick_lock);
    if (l_tick != NULL)
    {
        l_point = point;
        l_tick(l_tick_context, point);
        l_point = -1;
    }
    SDL_UnlockMutex(l_tick_lock);
}

void agent_vi(void)
{
    count(&l_vis);
    run_tick(M64P_AGENT_AFTER_VI);
}

void agent_paused(void)
{
    run_tick(M64P_AGENT_PAUSED);
}

void agent_before_swap(void)
{
    run_tick(M64P_AGENT_BEFORE_SWAP);
}

void agent_new_frame(void)
{
    count(&l_frames);
}

int agent_in_tick(void)
{
    return l_point != -1;
}

uint64_t agent_vi_count(void)
{
    /* written on this thread */
    return l_vis;
}

void agent_break_idle(void)
{
    /* in VR, keep the headset showing the last picture; the runtime paces this */
    if (!vr_idle_frame())
        SDL_Delay(10);
    run_tick(M64P_AGENT_AT_BREAK);
}

int agent_controller_merge(int control_id, uint32_t *input)
{
    int active;
    uint32_t keys;

    if (l_count_lock == NULL || control_id < 0 || control_id >= AGENT_PADS)
        return 0;
    SDL_LockMutex(l_count_lock);
    active = l_pad_active[control_id];
    keys = l_pad_keys[control_id];
    SDL_UnlockMutex(l_count_lock);
    if (!active)
        return 0;
    *input = (*input & ~AGENT_STICK_MASK) | (keys & (AGENT_BUTTON_MASK | AGENT_STICK_MASK));
    return 1;
}

EXPORT m64p_error CALL Agent_SetTick(m64p_agent_tick tick, void *context)
{
    if (!make_locks())
        return M64ERR_NO_MEMORY;
    SDL_LockMutex(l_tick_lock);
    l_tick = tick;
    l_tick_context = tick != NULL ? context : NULL;
    SDL_UnlockMutex(l_tick_lock);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_GetCounters(m64p_agent_counters *counters)
{
    /* the first version had neither loads nor saves */
    const int all = counters != NULL && counters->size >= sizeof(m64p_agent_counters);
    if (counters == NULL || counters->size < offsetof(m64p_agent_counters, loads))
        return M64ERR_INPUT_ASSERT;
    counters->vis = 0;
    counters->frames = 0;
    if (all)
        counters->loads = counters->saves = 0;
    if (l_count_lock == NULL)
        return M64ERR_SUCCESS;
    SDL_LockMutex(l_count_lock);
    counters->vis = l_vis;
    counters->frames = l_frames;
    if (all)
    {
        counters->loads = l_loads;
        counters->saves = l_saves;
    }
    SDL_UnlockMutex(l_count_lock);
    return M64ERR_SUCCESS;
}

void agent_state_loaded(void)
{
    count(&l_loads);
}

void agent_state_saved(void)
{
    count(&l_saves);
}

void agent_input(int control_id, uint32_t *keys, int *plugged)
{
    m64p_agent_input input;

    if (l_input_lock == NULL)
        return;
    SDL_LockMutex(l_input_lock);
    if (l_input_hook != NULL)
    {
        memset(&input, 0, sizeof(input));
        input.size = sizeof(input);
        input.control_id = control_id;
        input.keys = *keys;
        input.plugged = *plugged != 0;
        SDL_LockMutex(l_count_lock);
        input.vi = l_vis;
        input.loads = l_loads;
        input.saves = l_saves;
        SDL_UnlockMutex(l_count_lock);
        l_input_hook(l_input_context, &input);
        *keys = input.keys;
        *plugged = input.plugged != 0;
    }
    SDL_UnlockMutex(l_input_lock);
}

EXPORT m64p_error CALL Agent_SetInputHook(m64p_agent_input_hook hook, void *context)
{
    if (!make_locks())
        return M64ERR_NO_MEMORY;
    SDL_LockMutex(l_input_lock);
    l_input_hook = hook;
    l_input_context = hook != NULL ? context : NULL;
    SDL_UnlockMutex(l_input_lock);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_SetPad(int control_id, int active, uint32_t keys)
{
    if (control_id < 0 || control_id >= AGENT_PADS)
        return M64ERR_INPUT_ASSERT;
    if (!make_locks())
        return M64ERR_NO_MEMORY;
    SDL_LockMutex(l_count_lock);
    l_pad_active[control_id] = active != 0;
    l_pad_keys[control_id] = active ? keys : 0;
    SDL_UnlockMutex(l_count_lock);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_ReadScreen(void *pixels, int *width, int *height)
{
    if (!g_EmulatorRunning)
        return M64ERR_INVALID_STATE;
    if (width == NULL || height == NULL)
        return M64ERR_INPUT_ASSERT;
    if (gfx.readScreen == NULL)
        return M64ERR_UNSUPPORTED;
    /* Before the swap the new picture is in the back buffer; afterwards it
     * is on screen, in the front buffer. */
    gfx.readScreen(pixels, width, height, l_point == M64P_AGENT_BEFORE_SWAP ? 0 : 1);
    return M64ERR_SUCCESS;
}

/* ---- RDRAM ---- */

static int rdram_range(uint32_t address, size_t size)
{
    return size <= g_dev.rdram.dram_size && address <= g_dev.rdram.dram_size - size;
}

EXPORT m64p_error CALL Agent_GetMemoryInfo(m64p_agent_memory_info *info)
{
    if (info == NULL || info->size < sizeof(m64p_agent_memory_info))
        return M64ERR_INPUT_ASSERT;
    if (!g_EmulatorRunning || g_dev.rdram.dram == NULL)
        return M64ERR_INVALID_STATE;
    info->rdram_size = (uint32_t)g_dev.rdram.dram_size;
    info->entry_point = tohl(ROM_HEADER.PC);
    return M64ERR_SUCCESS;
}

/* RDRAM holds the N64's words as host words: a word reads the same on any
 * host, and bytes are reached through S8. */
EXPORT m64p_error CALL Agent_ReadMemory(uint32_t address, void *bytes, size_t size)
{
    const uint32_t *dram = g_dev.rdram.dram;
    uint8_t *out = (uint8_t *)bytes;
    size_t i = 0;

    if (!g_EmulatorRunning || dram == NULL || !agent_in_tick())
        return M64ERR_INVALID_STATE;
    if (bytes == NULL || !rdram_range(address, size))
        return M64ERR_INPUT_ASSERT;
    for (; i < size && ((address + i) & 3) != 0; ++i)
        out[i] = ((const uint8_t *)dram)[(address + i) ^ S8];
    for (; i + 4 <= size; i += 4)
    {
        const uint32_t word = dram[(address + i) >> 2];
        out[i] = (uint8_t)(word >> 24);
        out[i + 1] = (uint8_t)(word >> 16);
        out[i + 2] = (uint8_t)(word >> 8);
        out[i + 3] = (uint8_t)word;
    }
    for (; i < size; ++i)
        out[i] = ((const uint8_t *)dram)[(address + i) ^ S8];
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_WriteMemory(uint32_t address, const void *bytes, size_t size)
{
    uint8_t *dram = (uint8_t *)g_dev.rdram.dram;
    const uint8_t *in = (const uint8_t *)bytes;
    size_t i;

    if (!g_EmulatorRunning || dram == NULL || !agent_in_tick())
        return M64ERR_INVALID_STATE;
    if (bytes == NULL || !rdram_range(address, size))
        return M64ERR_INPUT_ASSERT;
    if (size == 0)
        return M64ERR_SUCCESS;
    for (i = 0; i < size; ++i)
        dram[(address + i) ^ S8] = in[i];
    invalidate_r4300_cached_code(&g_dev.r4300, R4300_KSEG0 + address, size);
    invalidate_r4300_cached_code(&g_dev.r4300, R4300_KSEG1 + address, size);
    return M64ERR_SUCCESS;
}

/* Where the CPU finds the page of virtual address `vaddr` now: a host pointer to
 * the page's first byte, in RDRAM (*in_rdram set) or in the cartridge image
 * (both hold host words, bytes through S8); NULL when nothing maps it. */
static const uint8_t *virtual_page(uint32_t vaddr, int *in_rdram)
{
    const uint8_t *dram = (const uint8_t *)g_dev.rdram.dram;
    const uint32_t page = vaddr & ~UINT32_C(0xfff);
    uint32_t physical;

    *in_rdram = 1;
    if ((vaddr & UINT32_C(0xc0000000)) == UINT32_C(0x80000000))
    {
        physical = page & UINT32_C(0x1fffffff);
        return physical < g_dev.rdram.dram_size ? dram + physical : NULL;
    }
#ifdef NEW_DYNAREC
    /* The recompiler runs a page through its own map, which follows the TLB
     * except for its speed hack for GoldenEye: that one runs the game's
     * 7Fxxxxxx code from the cartridge, where the game would page it into RDRAM
     * itself (see tlb_speed_hacks). */
    if (get_r4300_emumode(&g_dev.r4300) == EMUMODE_DYNAREC)
    {
        const uintptr_t map = g_dev.r4300.new_dynarec_hot_state.memory_map[vaddr >> 12];
        const uint8_t *rom = g_dev.cart.cart_rom.rom;
        const size_t rom_size = g_dev.cart.cart_rom.rom_size;
        uintptr_t host;

        if ((intptr_t)map < 0)
            return NULL;
        /* the map holds (host - vaddr) >> 2, with a write-protect flag on top */
        host = (uintptr_t)(map << 2) + page;
        if (host >= (uintptr_t)dram && host - (uintptr_t)dram < g_dev.rdram.dram_size)
            return (const uint8_t *)host;
        *in_rdram = 0;
        if (rom != NULL && rom_size >= 0x1000 && host >= (uintptr_t)rom &&
            host - (uintptr_t)rom <= rom_size - 0x1000)
            return (const uint8_t *)host;
        return NULL;
    }
#endif
    /* the TLB's table holds KSEG0 addresses of the pages (see tlb.c) */
    physical = g_dev.r4300.cp0.tlb.LUT_r[vaddr >> 12] & UINT32_C(0x1ffff000);
    if (g_dev.r4300.cp0.tlb.LUT_r[vaddr >> 12] == 0 || physical >= g_dev.rdram.dram_size)
        return NULL;
    return dram + physical;
}

EXPORT m64p_error CALL Agent_VirtualToPhysical(uint32_t vaddr, uint32_t *paddr)
{
    const uint8_t *page;
    int in_rdram;

    if (!g_EmulatorRunning || g_dev.rdram.dram == NULL)
        return M64ERR_INVALID_STATE;
    if (paddr == NULL)
        return M64ERR_INPUT_ASSERT;
    if ((vaddr & UINT32_C(0xc0000000)) == UINT32_C(0x80000000))
    {
        *paddr = vaddr & UINT32_C(0x1fffffff);
        return M64ERR_SUCCESS;
    }
    page = virtual_page(vaddr, &in_rdram);
    if (page == NULL)
        return M64ERR_INPUT_NOT_FOUND;
    if (!in_rdram)
        return M64ERR_UNSUPPORTED;
    *paddr = (uint32_t)(page - (const uint8_t *)g_dev.rdram.dram) | (vaddr & UINT32_C(0xfff));
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_ReadVirtual(uint32_t vaddr, void *bytes, size_t size)
{
    uint8_t *out = (uint8_t *)bytes;
    size_t done = 0;

    if (!g_EmulatorRunning || g_dev.rdram.dram == NULL || !agent_in_tick())
        return M64ERR_INVALID_STATE;
    if (bytes == NULL && size > 0)
        return M64ERR_INPUT_ASSERT;
    while (done < size)
    {
        const uint32_t address = vaddr + (uint32_t)done;
        uint32_t offset = address & UINT32_C(0xfff);
        size_t n = 0x1000 - offset;
        int in_rdram;
        const uint8_t *page = virtual_page(address, &in_rdram);

        if (page == NULL)
            return M64ERR_INPUT_NOT_FOUND;
        if (n > size - done)
            n = size - done;
        for (; n > 0; --n, ++offset)
            out[done++] = page[offset ^ S8];
    }
    return M64ERR_SUCCESS;
}

/* ---- CPU emulator ---- */

EXPORT int CALL Agent_GetCpuEmulator(void)
{
    if (!g_EmulatorRunning)
        return -1;
    return (int) get_r4300_emumode(&g_dev.r4300);
}

EXPORT m64p_error CALL Agent_SetCpuEmulator(int emulator)
{
    if (!g_EmulatorRunning)
        return M64ERR_INVALID_STATE;
    if (emulator < EMUMODE_PURE_INTERPRETER || emulator > EMUMODE_DYNAREC)
        return M64ERR_INPUT_ASSERT;
    if (!r4300_can_switch_emumode((unsigned int) emulator))
        return M64ERR_UNSUPPORTED;
    r4300_request_emumode(&g_dev.r4300, emulator);
    return M64ERR_SUCCESS;
}
