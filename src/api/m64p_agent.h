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

#ifdef __cplusplus
}
#endif

#endif /* #define M64P_AGENT_H */
