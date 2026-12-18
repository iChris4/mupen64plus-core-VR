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

#include <stddef.h>
#include <stdint.h>

#include "m64p_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Where the core calls the tick (its point argument). */
typedef enum {
    M64P_AGENT_AFTER_VI = 0,    /* after a vertical interrupt */
    M64P_AGENT_PAUSED = 1,      /* in the pause loop */
    M64P_AGENT_BEFORE_SWAP = 2, /* the video plugin drew a picture and is
                                   about to present it (its render callback) */
    M64P_AGENT_AT_BREAK = 3     /* the game is stopped by the debugger (see
                                   Agent_DebugGetState), as often as paused */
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
    uint64_t loads;         /* savestates loaded and resets asked for since the core
                             * started: emulation went somewhere else then */
    uint64_t saves;         /* savestates saved since the core started (the state is
                             * taken on the emulation thread: the next controller
                             * command comes after it). Callers that set the size
                             * without loads and saves get the other fields. */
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

/* The agent's N64 controller on controller control_id (0 to 3): keys in the
 * BUTTONS layout of m64p_plugin.h (buttons in bits 0 to 13, the stick's X
 * and Y as signed bytes in bits 16 to 23 and 24 to 31). It is merged after
 * the input plugin and the VR controllers: its buttons are added, its stick
 * replaces theirs, and it plugs the controller in. active 0 removes it.
 * Any thread. */
typedef m64p_error (*ptr_Agent_SetPad)(int control_id, int active, uint32_t keys);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetPad(int control_id, int active, uint32_t keys);
#endif

/* One controller command of the game (status, read, pak access): what
 * controller control_id (0 to 3) answers, after the input plugin, the VR
 * controllers and the agent's controller (Agent_SetPad). */
typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_input) */
    int control_id;
    uint32_t keys;          /* BUTTONS layout (see Agent_SetPad) */
    int plugged;            /* a controller answers; 0: the game finds none */
    uint64_t vi;            /* Agent_GetCounters' vis now */
    uint64_t loads;         /* Agent_GetCounters' loads now */
    uint64_t saves;         /* Agent_GetCounters' saves now */
} m64p_agent_input;

/* Called on the emulation thread at each controller command, before the
 * core reads the pak switch buttons; it may change keys and plugged (an issue
 * report records the input and plays it back). Not called during netplay. */
typedef void (*m64p_agent_input_hook)(void *context, m64p_agent_input *input);

/* Sets the hook, or removes it with NULL. Once this returns, the previous
 * hook is neither running nor called again. Any thread but the hook's. */
typedef m64p_error (*ptr_Agent_SetInputHook)(m64p_agent_input_hook hook, void *context);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetInputHook(m64p_agent_input_hook hook, void *context);
#endif

/* ---- RDRAM ---- */

typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_memory_info), set by the caller */
    uint32_t rdram_size;    /* bytes: 0x400000, or 0x800000 with the Expansion Pak */
    uint32_t entry_point;   /* the ROM header's boot address, where the boot code
                             * copies the first megabyte of the game's code */
} m64p_agent_memory_info;

/* Any thread; M64ERR_INVALID_STATE without a game. */
typedef m64p_error (*ptr_Agent_GetMemoryInfo)(m64p_agent_memory_info *info);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_GetMemoryInfo(m64p_agent_memory_info *info);
#endif

/* Copies `size` bytes of RDRAM from physical address `address` (KSEG0
 * 0x80000000 and KSEG1 0xA0000000 are the same memory), in the N64's byte
 * order (big-endian). Emulation thread: the copy is of one moment. */
typedef m64p_error (*ptr_Agent_ReadMemory)(uint32_t address, void *bytes, size_t size);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadMemory(uint32_t address, void *bytes, size_t size);
#endif

/* Writes `size` bytes in the N64's byte order to RDRAM at physical address
 * `address`, and invalidates the recompiled code there (through KSEG0 and
 * KSEG1), as the cheat engine does. Emulation thread. */
typedef m64p_error (*ptr_Agent_WriteMemory)(uint32_t address, const void *bytes, size_t size);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_WriteMemory(uint32_t address, const void *bytes, size_t size);
#endif

/* The physical address of virtual address `vaddr`: KSEG0 and KSEG1 directly,
 * the other segments where the CPU finds them now: through the TLB as the game
 * set it, or with the dynamic recompiler through its own map.
 * M64ERR_INPUT_NOT_FOUND when nothing maps it; M64ERR_UNSUPPORTED when the CPU
 * runs it from outside RDRAM (the recompiler's speed hack for GoldenEye runs the
 * game's 7Fxxxxxx code from the cartridge). Emulation thread. */
typedef m64p_error (*ptr_Agent_VirtualToPhysical)(uint32_t vaddr, uint32_t *paddr);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_VirtualToPhysical(uint32_t vaddr, uint32_t *paddr);
#endif

/* Reads `size` bytes at virtual address `vaddr` as the CPU sees them now, in
 * the N64's byte order (big-endian): from RDRAM, or from the cartridge for pages
 * the recompiler runs from there. M64ERR_INPUT_NOT_FOUND when a page of the
 * range is not mapped. In an agent tick. */
typedef m64p_error (*ptr_Agent_ReadVirtual)(uint32_t vaddr, void *bytes, size_t size);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadVirtual(uint32_t vaddr, void *bytes, size_t size);
#endif

/* ---- CPU emulator ---- */

/* The CPU emulator running the game: 0 pure interpreter, 1 cached
 * interpreter, 2 dynamic recompiler; -1 without a game. Any thread. */
typedef int (*ptr_Agent_GetCpuEmulator)(void);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT int CALL Agent_GetCpuEmulator(void);
#endif

/* The game goes on in CPU emulator `emulator` (as above) from the end of the
 * next interrupt, where savestates are taken: no restart, and the core's
 * settings don't change. Returns at once; Agent_GetCpuEmulator shows the
 * change (within a VI while the game runs). M64ERR_UNSUPPORTED when this
 * core can't: the dynarec of a core not built for x86-64 only starts at boot.
 * Any thread. */
typedef m64p_error (*ptr_Agent_SetCpuEmulator)(int emulator);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetCpuEmulator(int emulator);
#endif

/* ---- Debugger (a core built with DEBUGGER=1; the others return
 * M64ERR_UNSUPPORTED) ----
 *
 * Breakpoints stop the game, or record a hit and let it go on (trace).
 * Only the pure interpreter checks them all (Agent_SetCpuEmulator(0)): the
 * cached interpreter misses some and the dynamic recompiler checks none.
 * While the game is stopped, the emulation thread keeps calling the tick
 * (M64P_AGENT_AT_BREAK) and, in VR, keeps the headset showing the last
 * picture; stopping the emulation still works. */

/* Kinds: one of EXEC, or READ and/or WRITE. */
#define M64P_AGENT_BP_EXEC   0x01u  /* executing an instruction in the range (virtual addresses) */
#define M64P_AGENT_BP_READ   0x02u  /* reading a byte of the range (physical addresses) */
#define M64P_AGENT_BP_WRITE  0x04u  /* writing a byte of the range (physical addresses) */
/* Options */
#define M64P_AGENT_BP_TRACE  0x08u  /* record the hit and go on, instead of stopping */
#define M64P_AGENT_BP_RETURN 0x10u  /* EXEC on returns (jr ra): the condition, the hit and
                                       the stop wait for the end of the delay slot, where
                                       the result is in v0 and f0 */

/* Conditions: register cond_reg compared with cond_value, 32 bits. */
typedef enum {
    M64P_AGENT_COND_NONE = 0,
    M64P_AGENT_COND_EQ,
    M64P_AGENT_COND_NE,
    M64P_AGENT_COND_LT,     /* signed */
    M64P_AGENT_COND_LE,
    M64P_AGENT_COND_GT,
    M64P_AGENT_COND_GE,
    M64P_AGENT_COND_LTU,    /* unsigned */
    M64P_AGENT_COND_LEU,
    M64P_AGENT_COND_GTU,
    M64P_AGENT_COND_GEU,
    M64P_AGENT_COND_AND     /* a bit of cond_value is set */
} m64p_agent_cond;

/* cond_reg: 0 to 31 the general registers (their low 32 bits), or: */
#define M64P_AGENT_REG_VALUE 32 /* READ, WRITE: the bytes read or written */

typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_breakpoint), set by the caller
                             * (in a list: in the first one) */
    int id;                 /* set by the core; stays while it exists */
    uint32_t flags;         /* M64P_AGENT_BP_* */
    uint32_t address;       /* first byte */
    uint32_t end_address;   /* last byte (EXEC: the last instruction's address) */
    int cond;               /* m64p_agent_cond */
    int cond_reg;
    uint32_t cond_value;
    /* in Agent_DebugListBreakpoints: */
    int enabled;
    int agent;              /* added through Agent_DebugAddBreakpoint; 0 a debugger
                             * frontend's (it always stops) */
    uint64_t hits;          /* hits with the condition true */
} m64p_agent_breakpoint;

/* A recorded hit. GPRs are their low 32 bits. */
typedef struct {
    uint64_t number;        /* hits are numbered from 1 since Agent_DebugEnable */
    int id;                 /* the breakpoint */
    uint32_t kind;          /* M64P_AGENT_BP_EXEC, READ or WRITE, plus RETURN */
    uint32_t pc;            /* the instruction (a return: the jr) */
    uint32_t ra, sp;
    uint32_t a[4];
    uint32_t v0;            /* a return: after the delay slot */
    uint32_t f0;            /* bits of f0 as a single; a return: after the delay slot */
    uint32_t address;       /* READ, WRITE: the first byte (physical) */
    uint32_t value;         /* READ, WRITE: the bytes */
    uint32_t access_size;   /* READ, WRITE: 1, 2 or 4 bytes (a doubleword is two words) */
    uint64_t vi;            /* vertical interrupts so far (Agent_GetCounters) */
} m64p_agent_hit;

typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_debug_state), set by the caller */
    int enabled;            /* Agent_DebugEnable */
    int active;             /* the core checks breakpoints (also a debugger frontend's) */
    int stopped;            /* the game is stopped */
    uint64_t stops;         /* times it stopped: a new stop changes it */
    /* the last stop: */
    int id;                 /* the breakpoint; -1 a step or Agent_DebugBreak */
    uint32_t kind;          /* M64P_AGENT_BP_EXEC, READ or WRITE, plus RETURN; 0 a step
                             * or Agent_DebugBreak */
    uint32_t pc;            /* the instruction about to run; READ, WRITE: the one
                             * accessing memory */
    int delay_slot;         /* pc is in a jump's delay slot */
    uint32_t address;       /* READ, WRITE */
    uint32_t value;
    uint32_t access_size;
    /* */
    uint64_t hits;          /* the last recorded hit's number */
    int profiling;          /* Agent_DebugProfile */
} m64p_agent_debug_state;

/* Turns the agent's debugging on, or off: off removes the agent's
 * breakpoints, its hits and its call profile, and lets a stopped game go on.
 * Ending the emulation turns it off. Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugEnable)(int enable);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugEnable(int enable);
#endif

/* Adds a breakpoint (enabled) and sets bp->id. M64ERR_NO_MEMORY when the
 * core's list is full (128). Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugAddBreakpoint)(m64p_agent_breakpoint *bp);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugAddBreakpoint(m64p_agent_breakpoint *bp);
#endif

/* Removes the agent's breakpoint `id`, or all of them with -1. Emulation
 * thread. */
typedef m64p_error (*ptr_Agent_DebugRemoveBreakpoint)(int id);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugRemoveBreakpoint(int id);
#endif

/* Copies up to `max` breakpoints and sets *count to how many there are.
 * Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugListBreakpoints)(m64p_agent_breakpoint *list, unsigned int max, unsigned int *count);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugListBreakpoints(m64p_agent_breakpoint *list, unsigned int max, unsigned int *count);
#endif

/* Copies up to `max` recorded hits, oldest first, from number `first` (the
 * core keeps the last 32768: the first copied may be later). Emulation
 * thread. */
typedef m64p_error (*ptr_Agent_DebugReadHits)(uint64_t first, m64p_agent_hit *hits, unsigned int max, unsigned int *count);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugReadHits(uint64_t first, m64p_agent_hit *hits, unsigned int max, unsigned int *count);
#endif

/* Any thread. */
typedef m64p_error (*ptr_Agent_DebugGetState)(m64p_agent_debug_state *state);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugGetState(m64p_agent_debug_state *state);
#endif

/* A stopped game goes on: with steps 0 until a breakpoint stops it, else
 * for `steps` instructions (a delay slot is one; breakpoints are ignored).
 * M64ERR_INVALID_STATE when it isn't stopped. Any thread. */
typedef m64p_error (*ptr_Agent_DebugContinue)(int steps);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugContinue(int steps);
#endif

/* Stops the game before the next instruction the interpreter runs. Any
 * thread. */
typedef m64p_error (*ptr_Agent_DebugBreak)(void);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugBreak(void);
#endif

typedef struct {
    unsigned int size;          /* sizeof(m64p_agent_registers), set by the caller */
    uint32_t pc;                /* the program counter: after a READ or WRITE stop, the
                                 * accessing instruction + 4 */
    int delay_slot;
    uint64_t gpr[32];
    uint64_t hi, lo;
    uint32_t cp0[32];
    uint32_t fpr_single[32];    /* each register's bits as a single (with Status.FR 0,
                                 * the odd ones are the high halves of the even ones) */
    uint64_t fpr_double[32];    /* each register's bits as a double (Status.FR 0: the
                                 * even ones) */
    uint32_t fcr31;
} m64p_agent_registers;

/* Any time, but registers are only exact while stopped or in the tick.
 * Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugGetRegisters)(m64p_agent_registers *regs);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugGetRegisters(m64p_agent_registers *regs);
#endif

/* reg: 1 to 31 a general register, or one of these. */
#define M64P_AGENT_REG_PC          32  /* stopped at an EXEC breakpoint or a step,
                                          not in a delay slot, pure interpreter */
#define M64P_AGENT_REG_HI          33
#define M64P_AGENT_REG_LO          34
#define M64P_AGENT_REG_FPR_SINGLE  64  /* + register: its bits as a single */
#define M64P_AGENT_REG_FPR_DOUBLE  96  /* + register: its bits as a double */

/* Emulation thread, while stopped. */
typedef m64p_error (*ptr_Agent_DebugSetRegister)(int reg, uint64_t value);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugSetRegister(int reg, uint64_t value);
#endif

/* The call profile: each call the interpreter makes (jal, jalr, and the
 * branches that link) counted by call site and target. On starts a new one.
 * Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugProfile)(int on);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugProfile(int on);
#endif

typedef struct {
    uint32_t target;
    uint32_t site;          /* the calling instruction */
    uint64_t count;
} m64p_agent_call;

/* Copies up to `max` entries of the profile and sets *count to how many it
 * has, *lost to the calls it could not count (it holds 16384 entries).
 * Emulation thread. */
typedef m64p_error (*ptr_Agent_DebugReadProfile)(m64p_agent_call *calls, unsigned int max, unsigned int *count, uint64_t *lost);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugReadProfile(m64p_agent_call *calls, unsigned int max, unsigned int *count, uint64_t *lost);
#endif

/* The instruction as text ("addiu sp, sp, -0x18"); pc places the branch
 * targets. Any thread. */
typedef m64p_error (*ptr_Agent_DebugDisassemble)(uint32_t instruction, uint32_t pc, char *text, size_t size);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_DebugDisassemble(uint32_t instruction, uint32_t pc, char *text, size_t size);
#endif

/* ---- VR (a core built with VR; the others return M64ERR_UNSUPPORTED) ---- */

/* A head pose relative to home: rotation yaw, then pitch, then roll. */
typedef struct {
    float yaw_deg;      /* positive turns right */
    float pitch_deg;    /* positive looks up */
    float roll_deg;     /* positive tilts the head to the left */
    float x, y, z;      /* metres from home: right, up, back */
} m64p_agent_head;

/* The agent's head instead of the tracked one, for rendering and for the
 * views submitted with the pictures; NULL gives the tracked head back. The
 * eyes keep their offsets and field of view from the tracked ones. Any
 * thread. */
typedef m64p_error (*ptr_Agent_SetVRHead)(const m64p_agent_head *head);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetVRHead(const m64p_agent_head *head);
#endif

#define M64P_AGENT_HAND_A    0x1u
#define M64P_AGENT_HAND_B    0x2u
#define M64P_AGENT_HAND_MENU 0x4u
#define M64P_AGENT_HAND_LEFT_STICK 0x8u   /* the left thumbstick's click: opens and closes the VR menu */
#define M64P_AGENT_HAND_X    0x10u      /* the left hand's buttons */
#define M64P_AGENT_HAND_Y    0x20u
#define M64P_AGENT_HAND_RIGHT_STICK 0x40u /* the right thumbstick's click */

/* The VR controllers' inputs, as the core reads them for the N64
 * controller they play as ([VR] ControllerPort). */
typedef struct {
    float stick[2][2];      /* [left, right][x, y], -1 to 1, right and up positive */
    float trigger[2];       /* [left, right], 0 to 1 */
    float grip[2];
    uint32_t buttons;       /* M64P_AGENT_HAND_* */
} m64p_agent_hands;

/* The agent's VR controller inputs instead of the real ones (or the
 * simulated ones); NULL gives them back. Any thread. */
typedef m64p_error (*ptr_Agent_SetVRHands)(const m64p_agent_hands *hands);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetVRHands(const m64p_agent_hands *hands);
#endif

typedef struct {
    unsigned int size;          /* sizeof(m64p_agent_vr_info), set by the caller */
    int state;                  /* m64p_vr_state */
    int simulated;              /* the simulated headset (M64P_VR_SIMULATE) */
    unsigned int image_width;   /* eye images */
    unsigned int image_height;
    int tracking_mode;          /* [VR] TrackingMode */
    int head_valid;             /* views were located */
    m64p_agent_head head;       /* the head the pictures are rendered from */
    float fov_deg[2][4];        /* per eye: left, right, up, down (left and down negative) */
    int agent_head;             /* Agent_SetVRHead is set */
    int agent_hands;            /* Agent_SetVRHands is set */
    int controller_port;        /* N64 controller the VR controllers play as, 1 to 4; 0 none */
    int layer;                  /* m64p_vr_layer of the last submission */
    uint64_t pictures;          /* pictures submitted in this session */
    uint64_t frames;            /* headset frames ended in this session */
    uint64_t captured;          /* the last picture copied for Agent_ReadEye, 0 none */
    uint64_t frame_id;          /* m64p_vr_frame.frame_id of the views located last */
    uint64_t captured_frame_id; /* frame_id of the views the captured picture was drawn
                                 * with (games draw ahead of the picture shown); 0 unknown */
} m64p_agent_vr_info;

/* Any thread. */
typedef m64p_error (*ptr_Agent_GetVRInfo)(m64p_agent_vr_info *info);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_GetVRInfo(m64p_agent_vr_info *info);
#endif

/* Copies each picture's eye images for Agent_ReadEye for the next
 * `seconds` seconds (0 stops). A copy costs one image copy per eye on the
 * GPU, so the frontend renews this while an agent works. Any thread. */
typedef m64p_error (*ptr_Agent_SetEyeCapture)(int seconds);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetEyeCapture(int seconds);
#endif

typedef struct {
    unsigned int size;      /* sizeof(m64p_agent_eye_info), set by the caller */
    int width, height;      /* the picture: the area of the eye image submitted */
    int layer;              /* m64p_vr_layer it was submitted in */
    uint64_t picture;       /* its number (m64p_agent_vr_info.pictures) */
} m64p_agent_eye_info;

/* The last copied picture of eye 0 (left) or 1 (right): RGBA, 8 bits per
 * component as stored in the eye image (sRGB images not decoded), rows
 * bottom-up, width * 4 bytes each. With pixels NULL, only the info; size
 * is the buffer's size in bytes. Emulation thread. */
typedef m64p_error (*ptr_Agent_ReadEye)(int eye, void *pixels, size_t size, m64p_agent_eye_info *info);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadEye(int eye, void *pixels, size_t size, m64p_agent_eye_info *info);
#endif

/* The VR controllers' aim (the laser pointers of the VR menu) instead of the
 * tracked ones, or none (NULL) */
typedef struct {
    unsigned int size;          /* sizeof(m64p_agent_aim), set by the caller */
    int valid[2];               /* [left, right]: this hand's aim is given, else it is not tracked */
    m64p_agent_head pose[2];    /* from home, as the head: yaw, pitch, roll, then position */
    int at_canvas[2];           /* aim from the pose's position at a point of the open menu's
                                 * canvas instead of the pose's angles */
    float canvas_x[2], canvas_y[2]; /* the point, canvas pixels from the top left */
} m64p_agent_aim;

/* Any thread. */
typedef m64p_error (*ptr_Agent_SetVRAim)(const m64p_agent_aim *aim);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_SetVRAim(const m64p_agent_aim *aim);
#endif

/* The VR menu (api/m64p_vr.h), as of the last headset frame */
typedef struct {
    unsigned int size;          /* sizeof(m64p_agent_vr_menu), set by the caller */
    int callback;               /* a frontend registered its menu */
    int open;
    unsigned int open_serial;
    int toast;                  /* the toast shows */
    int withheld;               /* the VR controllers are kept from the game */
    int pick_armed;
    int pick_hand;              /* -1 none */
    unsigned int picks;
    float pick_u, pick_v;
    int pick_in_picture;
    int tracked[2];             /* per hand, as m64p_vr_menu_hand */
    int on_panel[2];
    float x[2], y[2];
    unsigned int presses[2];
    unsigned int releases[2];
    float wheel[2];
    float panel_width, panel_height;    /* metres */
    float panel_distance;       /* from the head when placed, metres */
    uint64_t drawn;             /* panel images drawn in this session */
} m64p_agent_vr_menu;

/* Any thread. */
typedef m64p_error (*ptr_Agent_GetVRMenu)(m64p_agent_vr_menu *menu);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_GetVRMenu(m64p_agent_vr_menu *menu);
#endif

/* The panel's last image drawn while Agent_SetEyeCapture is on (or, with
 * the simulated headset, the last one drawn): RGBA as stored, rows
 * bottom-up, M64VR_MENU_IMAGE_WIDTH x HEIGHT; with pixels NULL, only the
 * size. Emulation thread. */
typedef m64p_error (*ptr_Agent_ReadVRMenu)(void *pixels, size_t size, int *width, int *height);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadVRMenu(void *pixels, size_t size, int *width, int *height);
#endif

/* Agent_ReadEye with the picture scaled down on the GPU to at most max_width
 * pixels wide, its aspect kept (never scaled up; 0 or less: as is), so that
 * little is read back: info gives the size read. Emulation thread. */
typedef m64p_error (*ptr_Agent_ReadEyeScaled)(int eye, int max_width, void *pixels, size_t size,
                                              m64p_agent_eye_info *info);
#if defined(M64P_CORE_PROTOTYPES)
EXPORT m64p_error CALL Agent_ReadEyeScaled(int eye, int max_width, void *pixels, size_t size,
                                           m64p_agent_eye_info *info);
#endif

#ifdef __cplusplus
}
#endif

#endif /* #define M64P_AGENT_H */
