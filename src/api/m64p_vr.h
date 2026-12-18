/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - m64p_vr.h                                          *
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

/* Virtual reality (OpenXR) functions exported by the core to video plugins.
 *
 * The core owns the OpenXR instance, session, swapchains and frame loop. A video
 * plugin looks these functions up by name from the core library handle, the same
 * way it finds the VidExt_* functions. Missing symbols (an older core, or an MSVC
 * build) mean "no VR"; so does VR_IsEnabled() returning 0.
 *
 * All calls except VR_IsEnabled, VR_GetState and VR_Recenter must be made on the
 * thread that owns the plugin's graphics context, with that context current.
 *
 * Typical use by an OpenGL plugin:
 *   - after its window and context exist: if (VR_IsEnabled()) VR_Init(M64VR_GFX_OPENGL, NULL, &info)
 *   - at the first display list of each game frame: VR_GetFrame(&frame), and render with frame.rig[]
 *   - when presenting: for each eye VR_AcquireImage / draw into the image / VR_ReleaseImage,
 *     then VR_Submit with the views the images were rendered with
 *   - before destroying its context: VR_Shutdown()
 * The core calls xrWaitFrame / xrBeginFrame itself, once per vertical interrupt.
 */

#if !defined(M64P_VR_H)
#define M64P_VR_H

#include <stdint.h>

#include "m64p_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 1.1: the frontend's menu in the headset (VR_Menu*)
 * 1.2: the controllers' inputs in the menu's frames, VR_MenuSetCapture */
#define M64P_VR_API_VERSION 0x010200

typedef enum {
    M64VR_GFX_OPENGL = 1,
    M64VR_GFX_OPENGL_ES,
    M64VR_GFX_VULKAN
} m64p_vr_gfx_api;

typedef enum {
    M64VR_STATE_DISABLED = 0,   /* not built in, or [VR] Enabled is false */
    M64VR_STATE_UNAVAILABLE,    /* enabled, but no session (no runtime, no headset, or not initialized) */
    M64VR_STATE_IDLE,           /* session exists but is not running (headset asleep, app in the background) */
    M64VR_STATE_RUNNING,        /* frames are submitted but not shown */
    M64VR_STATE_VISIBLE,        /* shown in the headset */
    M64VR_STATE_FOCUSED,        /* shown and receiving input */
    M64VR_STATE_LOST            /* session or instance lost: call VR_Shutdown */
} m64p_vr_state;

/* m64p_vr_frame.flags */
#define M64VR_FRAME_ORIENTATION_VALID 0x1u
#define M64VR_FRAME_POSITION_VALID    0x2u
#define M64VR_FRAME_SHOULD_RENDER     0x4u  /* the runtime will show this frame */
#define M64VR_FRAME_HOME_VALID        0x8u  /* rig[] is relative to a captured home pose */

/* Same memory layout as XrPosef: orientation quaternion, then position in metres. */
typedef struct {
    float qx, qy, qz, qw;
    float px, py, pz;
} m64p_vr_pose;

/* Same memory layout as XrFovf: half angles in radians, left and down are negative. */
typedef struct {
    float left, right, up, down;
} m64p_vr_fov;

typedef struct {
    m64p_vr_pose pose;
    m64p_vr_fov fov;
} m64p_vr_view;

typedef struct {
    uint32_t size;              /* set by the caller to sizeof(m64p_vr_frame) */
    uint32_t flags;             /* M64VR_FRAME_* */
    uint64_t frame_id;          /* increments every time the core locates new views */
    int64_t display_time;       /* predicted display time, runtime clock, nanoseconds */
    int64_t display_period;     /* nanoseconds */
    m64p_vr_view view[2];       /* eye views in the reference space, tracking mode applied: submit these unchanged */
    m64p_vr_view rig[2];        /* the same views relative to the home pose, metres, +X right, +Y up, -Z forward */
    float camera_offset[3];     /* game camera offset in rig space, metres (CameraHeight, CameraForward); 3D scenes only */
    float units_per_meter;      /* game units per metre */
    float screen_distance;      /* virtual screen centre in rig space is (0, 0, -screen_distance) */
    float screen_height;        /* virtual screen height in metres; its width is height * aspect */
} m64p_vr_frame;

typedef struct {
    uint32_t size;              /* set by the caller to sizeof(m64p_vr_swapchain_info) */
    uint32_t width, height;     /* per-eye swapchain image size */
    int64_t format;             /* graphics API format, e.g. GL_SRGB8_ALPHA8 */
    uint32_t is_srgb;           /* 1: store gamma-encoded values verbatim (GL_FRAMEBUFFER_SRGB stays disabled) */
} m64p_vr_swapchain_info;

typedef enum {
    M64VR_LAYER_NONE = 0,       /* submit nothing (black) */
    M64VR_LAYER_PROJECTION,     /* one image per eye, rendered with view[] */
    M64VR_LAYER_QUAD_MONO,      /* eye 0 image on the virtual screen, seen by both eyes */
    M64VR_LAYER_QUAD_STEREO     /* eye 0 image to the left eye, eye 1 image to the right eye, on the virtual screen */
} m64p_vr_layer;

typedef struct {
    int32_t x, y, width, height;
} m64p_vr_rect;

typedef struct {
    uint32_t size;              /* set by the caller to sizeof(m64p_vr_submit) */
    m64p_vr_layer layer;
    uint64_t frame_id;          /* frame_id of the views the images were rendered with */
    m64p_vr_view view[2];       /* PROJECTION: the views the images were rendered with, from m64p_vr_frame.view */
    m64p_vr_rect rect[2];       /* area of each eye's swapchain image that holds the picture */
    float quad_aspect;          /* QUAD_*: width / height of the screen */
} m64p_vr_submit;

typedef int           (*ptr_VR_IsEnabled)(void);
typedef m64p_error    (*ptr_VR_Init)(m64p_vr_gfx_api, const void *, m64p_vr_swapchain_info *);
typedef m64p_error    (*ptr_VR_Shutdown)(void);
typedef m64p_vr_state (*ptr_VR_GetState)(void);
typedef m64p_error    (*ptr_VR_GetFrame)(m64p_vr_frame *);
typedef m64p_error    (*ptr_VR_AcquireImage)(int, uint64_t *);
typedef m64p_error    (*ptr_VR_ReleaseImage)(int);
typedef m64p_error    (*ptr_VR_Submit)(const m64p_vr_submit *);
typedef m64p_error    (*ptr_VR_Recenter)(void);

#if defined(M64P_CORE_PROTOTYPES)
/* 1 when the core was built with VR support and [VR] Enabled is true. Needs no context. */
EXPORT int           CALL VR_IsEnabled(void);
/* Creates the session for the current context. binding: NULL to use the current context
 * (OpenGL on Windows: wglGetCurrentDC / wglGetCurrentContext), otherwise a pointer to an
 * OpenXR graphics binding structure. Fails when no runtime or headset is available. */
EXPORT m64p_error    CALL VR_Init(m64p_vr_gfx_api api, const void *binding, m64p_vr_swapchain_info *info);
/* Ends and destroys the session and its swapchains. The context must still be current. */
EXPORT m64p_error    CALL VR_Shutdown(void);
EXPORT m64p_vr_state CALL VR_GetState(void);
/* Copies the most recently located views. Never blocks. */
EXPORT m64p_error    CALL VR_GetFrame(m64p_vr_frame *frame);
/* Acquires and waits for the next image of eye 0 or 1; returns its GL texture name. */
EXPORT m64p_error    CALL VR_AcquireImage(int eye, uint64_t *image);
/* Flushes the graphics queue and releases the acquired image of an eye. */
EXPORT m64p_error    CALL VR_ReleaseImage(int eye);
/* Ends the current frame with these layers, and keeps them for repeated frames. */
EXPORT m64p_error    CALL VR_Submit(const m64p_vr_submit *submit);
/* Makes the current head pose the new home. Any thread. */
EXPORT m64p_error    CALL VR_Recenter(void);
#endif

/* ------------------------------------------------------------------ menu
 *
 * A frontend's menu in the headset: a panel the frontend draws (with Dear
 * ImGui, say), which the core shows in front of the user, operated with the
 * VR controllers' laser pointers, and a toast for short notices. The core
 * places and composites them, reads the controllers (the left thumbstick
 * click opens and closes the menu, the right one for a left-handed player,
 * and the left menu button closes it) and keeps the VR controllers from the
 * game while the menu is open, and the inputs held when it closes until they
 * are released.
 *
 * The frontend registers a callback. The core calls it once per headset
 * frame of a running session, while emulation runs and while it is paused,
 * on the emulation thread with the video plugin's context current. When the
 * frame shows the panel or the toast, the call hands it the panel's image to
 * draw into, which the core then shows; otherwise it may poll its own state.
 */

/* The panel's image: the canvas, then the laser beams' two strips (the
 * pointer's, the pick's: a bright core along the middle, fading out at the
 * top, the far end) and the pick's ring (a circle in a square, at the top).
 * Drawn as on a GL screen: the top row is the image's last row in memory
 * (a viewport over the whole image and y up in clip space), and positions
 * are given from the top left. */
#define M64VR_MENU_CANVAS_WIDTH     1440
#define M64VR_MENU_CANVAS_HEIGHT    1080
#define M64VR_MENU_STRIP_WIDTH      16
#define M64VR_MENU_RING_SIZE        64
#define M64VR_MENU_IMAGE_WIDTH      (M64VR_MENU_CANVAS_WIDTH + 2 * M64VR_MENU_STRIP_WIDTH + M64VR_MENU_RING_SIZE)
#define M64VR_MENU_IMAGE_HEIGHT     M64VR_MENU_CANVAS_HEIGHT
/* The toast: the top left of the canvas, drawn while the menu is closed */
#define M64VR_MENU_TOAST_WIDTH      960
#define M64VR_MENU_TOAST_HEIGHT     144

typedef enum {
    M64VR_MENU_FRAME = 1,       /* a headset frame */
    M64VR_MENU_SESSION_END      /* the session ends: release the GL objects made for the menu */
} m64p_vr_menu_event;

typedef struct {
    uint32_t tracked;           /* the controller's aim pose is known */
    uint32_t on_panel;          /* its laser meets the canvas (the menu is open) */
    float x, y;                 /* there, in canvas pixels from the top left */
    uint32_t presses;           /* select presses (trigger, or A on the right hand) while the menu
                                 * was open, counted since the session began; a press that picked
                                 * is not counted */
    uint32_t releases;          /* ... and their releases (one for each press, closing included) */
    float wheel;                /* thumbstick scrolling while the menu was open, in wheel steps, up
                                 * positive, accumulated since the session began */
} m64p_vr_menu_hand;

/* The controllers' buttons (m64p_vr_menu_inputs.buttons) */
#define M64VR_MENU_INPUT_A              0x01u   /* right hand, lower */
#define M64VR_MENU_INPUT_B              0x02u   /* right hand, upper */
#define M64VR_MENU_INPUT_MENU           0x04u   /* left hand */
#define M64VR_MENU_INPUT_LEFT_STICK     0x08u   /* the left thumbstick's click */
#define M64VR_MENU_INPUT_X              0x10u   /* left hand, lower */
#define M64VR_MENU_INPUT_Y              0x20u   /* left hand, upper */
#define M64VR_MENU_INPUT_RIGHT_STICK    0x40u   /* the right thumbstick's click */

/* The controllers' inputs as they are (the hands not swapped for a
 * left-handed player), for a frontend binding them (see VR_MenuSetCapture) */
typedef struct {
    float stick[2][2];          /* [left, right][x, y], -1 to 1, right and up positive */
    float trigger[2];           /* [left, right], 0 to 1 */
    float grip[2];
    uint32_t buttons;           /* M64VR_MENU_INPUT_* */
    uint32_t readable;          /* the controllers could be read (the session has the focus) */
} m64p_vr_menu_inputs;

typedef struct {
    uint32_t size;              /* sizeof(m64p_vr_menu_frame) */
    m64p_vr_menu_event event;
    uint32_t texture;           /* not 0: the GL texture (M64VR_MENU_IMAGE_WIDTH x HEIGHT, RGBA8, the
                                 * core's: its parts are copied into the headset's swapchains) to
                                 * draw the panel's image into now, through a framebuffer of the
                                 * callback's (clear it to transparent black first, and blend
                                 * premultiplied: the layers use the source alpha) */
    uint32_t is_srgb;           /* the headset shows the values as gamma-encoded (sRGB): write them
                                 * verbatim (GL_FRAMEBUFFER_SRGB disabled) */
    uint32_t open;              /* the menu is open: draw the canvas, strips and ring */
    uint32_t open_serial;       /* counts the openings */
    uint32_t toast;             /* the toast shows (the menu is closed): draw it at the top left */
    uint32_t pick_armed;        /* VR_MenuSetPick armed a pick */
    int32_t pick_hand;          /* the hand whose beam would pick now (pointing off the panel), -1 none */
    uint32_t picks;             /* picks made since the session began */
    float pick_u, pick_v;       /* the last one's point in the left eye's picture, 0 to 1 from the top left */
    uint32_t pick_in_picture;   /* it fell in the picture of an immersive (projection) layer */
    int64_t time_ns;            /* host time of the call */
    m64p_vr_menu_hand hand[2];  /* left, right */
    /* 1.2 (size covers them) */
    m64p_vr_menu_inputs inputs;
    uint32_t capture;           /* VR_MenuSetCapture holds the controllers for the frontend */
} m64p_vr_menu_frame;

typedef void (*m64p_vr_menu_callback)(void *context, const m64p_vr_menu_frame *frame);

typedef m64p_error (*ptr_VR_MenuSetCallback)(m64p_vr_menu_callback, void *);
typedef m64p_error (*ptr_VR_MenuSetOpen)(int);
typedef m64p_error (*ptr_VR_MenuSetPick)(int);
typedef m64p_error (*ptr_VR_MenuShowToast)(unsigned int);
typedef m64p_error (*ptr_VR_MenuPulse)(int, float, unsigned int);
typedef m64p_error (*ptr_VR_MenuSetCapture)(int);

#if defined(M64P_CORE_PROTOTYPES)
/* The frontend's callback, or none (NULL). Any thread but the callback's. */
EXPORT m64p_error    CALL VR_MenuSetCallback(m64p_vr_menu_callback callback, void *context);
/* Opens (1) or closes (0) the menu at the next headset frame. Any thread. */
EXPORT m64p_error    CALL VR_MenuSetOpen(int open);
/* Arms (1) or disarms (0) a pick: while the menu is open, a hand pointing
 * off the panel shows a pick beam reaching the virtual screen's distance,
 * and its select press picks the point at the beam's end in the left eye's
 * picture (m64p_vr_menu_frame.picks) and disarms. Any thread. */
EXPORT m64p_error    CALL VR_MenuSetPick(int armed);
/* Shows the toast for `ms` milliseconds (0 hides it), while the menu is closed. Any thread. */
EXPORT m64p_error    CALL VR_MenuShowToast(unsigned int ms);
/* A short vibration of a controller, 0 left or 1 right (amplitude 0 to 1). Any thread. */
EXPORT m64p_error    CALL VR_MenuPulse(int hand, float amplitude, unsigned int ms);
/* 1.2: while on (1) and the menu is open, the controllers are the
 * frontend's alone (to bind one of their inputs, read from the frames'
 * inputs): no select presses, releases or scrolling are counted, and
 * neither the thumbstick click nor the menu button closes the menu. A press
 * held when it starts is released; one held when it ends does not count.
 * Off (0), or when the menu closes. Any thread. */
EXPORT m64p_error    CALL VR_MenuSetCapture(int on);
#endif

#ifdef __cplusplus
}
#endif

#endif /* #define M64P_VR_H */
