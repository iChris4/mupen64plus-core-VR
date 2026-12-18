/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_internal.h                                   *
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

/* State shared by the files of the OpenXR host. Everything here runs on the
 * emulation thread, which is also the thread that owns the plugin's context;
 * only recenter_requested is written from other threads. */

#if !defined(M64P_VR_INTERNAL_H)
#define M64P_VR_INTERNAL_H

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <unknwn.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_OPENGL
#endif

/* The loader is opened at run time, so a missing loader never stops the core from loading. */
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <stdint.h>

#include "api/m64p_types.h"
#include "api/m64p_vr.h"

/* OpenXR functions resolved through xrGetInstanceProcAddr. */
struct vr_xr_functions {
    PFN_xrGetInstanceProcAddr GetInstanceProcAddr;
    PFN_xrEnumerateInstanceExtensionProperties EnumerateInstanceExtensionProperties;
    PFN_xrCreateInstance CreateInstance;
    PFN_xrDestroyInstance DestroyInstance;
    PFN_xrGetInstanceProperties GetInstanceProperties;
    PFN_xrResultToString ResultToString;
    PFN_xrGetSystem GetSystem;
    PFN_xrGetSystemProperties GetSystemProperties;
    PFN_xrEnumerateViewConfigurationViews EnumerateViewConfigurationViews;
    PFN_xrCreateSession CreateSession;
    PFN_xrDestroySession DestroySession;
    PFN_xrBeginSession BeginSession;
    PFN_xrEndSession EndSession;
    PFN_xrRequestExitSession RequestExitSession;
    PFN_xrPollEvent PollEvent;
    PFN_xrCreateReferenceSpace CreateReferenceSpace;
    PFN_xrDestroySpace DestroySpace;
    PFN_xrEnumerateSwapchainFormats EnumerateSwapchainFormats;
    PFN_xrCreateSwapchain CreateSwapchain;
    PFN_xrDestroySwapchain DestroySwapchain;
    PFN_xrEnumerateSwapchainImages EnumerateSwapchainImages;
    PFN_xrAcquireSwapchainImage AcquireSwapchainImage;
    PFN_xrWaitSwapchainImage WaitSwapchainImage;
    PFN_xrReleaseSwapchainImage ReleaseSwapchainImage;
    PFN_xrWaitFrame WaitFrame;
    PFN_xrBeginFrame BeginFrame;
    PFN_xrEndFrame EndFrame;
    PFN_xrLocateViews LocateViews;
#if defined(XR_USE_GRAPHICS_API_OPENGL)
    PFN_xrGetOpenGLGraphicsRequirementsKHR GetOpenGLGraphicsRequirementsKHR;
#endif
    /* actions (vr_input.c); without them the VR controllers are not used */
    PFN_xrStringToPath StringToPath;
    PFN_xrPathToString PathToString;
    PFN_xrCreateActionSet CreateActionSet;
    PFN_xrCreateAction CreateAction;
    PFN_xrSuggestInteractionProfileBindings SuggestInteractionProfileBindings;
    PFN_xrAttachSessionActionSets AttachSessionActionSets;
    PFN_xrGetCurrentInteractionProfile GetCurrentInteractionProfile;
    PFN_xrSyncActions SyncActions;
    PFN_xrGetActionStateBoolean GetActionStateBoolean;
    PFN_xrGetActionStateFloat GetActionStateFloat;
    PFN_xrGetActionStateVector2f GetActionStateVector2f;
    PFN_xrApplyHapticFeedback ApplyHapticFeedback;
    PFN_xrStopHapticFeedback StopHapticFeedback;
    /* the aim poses of the VR menu's laser pointers */
    PFN_xrCreateActionSpace CreateActionSpace;
    PFN_xrLocateSpace LocateSpace;
};

enum vr_tracking_mode {
    VR_TRACKING_6DOF = 0,   /* head rotation and position */
    VR_TRACKING_3DOF = 1,   /* head rotation only; the head stays at home */
    VR_TRACKING_NONE = 2    /* the picture follows the head */
};

/* The N64 controller's inputs, as [VR] Map* binds them (vr_config.c) */
enum vr_n64_input {
    VR_N64_A, VR_N64_B, VR_N64_Z, VR_N64_L, VR_N64_R, VR_N64_START,
    VR_N64_C_UP, VR_N64_C_DOWN, VR_N64_C_LEFT, VR_N64_C_RIGHT,
    VR_N64_D_UP, VR_N64_D_DOWN, VR_N64_D_LEFT, VR_N64_D_RIGHT,
    VR_N64_STICK,
    VR_N64_COUNT
};

/* The VR inputs a binding names, for a right-handed player (the left-handed
 * swap mirrors the hands first). The analog stick takes a whole stick; the
 * others, any of the rest. The left thumbstick's click opens the VR menu:
 * never bound. */
enum vr_source {
    VR_SRC_NONE,
    VR_SRC_A, VR_SRC_B, VR_SRC_X, VR_SRC_Y, VR_SRC_MENU, VR_SRC_RIGHT_STICK_CLICK,
    VR_SRC_LEFT_TRIGGER, VR_SRC_RIGHT_TRIGGER, VR_SRC_LEFT_GRIP, VR_SRC_RIGHT_GRIP,
    VR_SRC_LEFT_STICK_UP, VR_SRC_LEFT_STICK_DOWN, VR_SRC_LEFT_STICK_LEFT, VR_SRC_LEFT_STICK_RIGHT,
    VR_SRC_RIGHT_STICK_UP, VR_SRC_RIGHT_STICK_DOWN, VR_SRC_RIGHT_STICK_LEFT, VR_SRC_RIGHT_STICK_RIGHT,
    VR_SRC_LEFT_STICK, VR_SRC_RIGHT_STICK,
    VR_SRC_COUNT
};

struct vr_config {
    int enabled;
    int tracking_mode;
    float units_per_meter;
    float camera_height;
    float camera_forward;
    float screen_distance;
    float screen_height;
    float render_scale;
    int recenter_on_start;
    int controller_port;        /* N64 controller the VR controllers drive, 1 to 4; 0 = none */
    float controller_rumble;    /* vibration strength of the rumble pak, 0 = off */
    struct vr_mapping {
        int source;             /* VR_SRC_*, VR_SRC_NONE: not played */
        int modifier;           /* VR_SRC_*: held with it; VR_SRC_NONE: alone */
    } map[VR_N64_COUNT];        /* ([VR] Map*) */
    int left_handed;            /* the hands swap roles for the game (and the menu's toggle) */
};

/* The VR controllers' inputs; vr_input.c turns them into an N64 controller.
 * The same bits as M64VR_MENU_INPUT_* and M64P_AGENT_HAND_*. */
enum {
    VR_HAND_A = 1 << 0,
    VR_HAND_B = 1 << 1,
    VR_HAND_MENU = 1 << 2,
    VR_HAND_LEFT_STICK = 1 << 3,    /* the left thumbstick's click: the VR menu */
    VR_HAND_X = 1 << 4,             /* the left hand's lower and upper buttons */
    VR_HAND_Y = 1 << 5,
    VR_HAND_RIGHT_STICK = 1 << 6    /* the right thumbstick's click */
};

struct vr_hands {
    float stick[2][2];          /* [left, right][x, y], -1 to 1, right and up positive */
    float trigger[2];           /* [left, right], 0 to 1 */
    float grip[2];
    unsigned int buttons;       /* VR_HAND_* */
    int aim_valid[2];           /* the aim pose (the VR menu's laser) is known */
    XrPosef aim[2];             /* in the LOCAL reference space, -Z along the laser */
};

#define VR_MAX_SWAPCHAIN_IMAGES 8

struct vr_state {
    /* loader, kept from the first VR_Init until CoreShutdown */
    void *loader;
    /* instance, one per VR_Init / VR_Shutdown like the session: SteamVR shows
     * its home to a second session of a kept instance (the first one exited) */
    XrInstance instance;
    XrSystemId system;

    /* session, one per VR_Init / VR_Shutdown */
    XrSession session;
    XrSpace local_space;
    XrSessionState session_state;
    int session_running;        /* between xrBeginSession and xrEndSession */
    int lost;

    /* one color swapchain per eye */
    XrSwapchain swapchain[2];
    uint32_t sc_width, sc_height;
    int64_t sc_format;
    int sc_srgb;
    uint32_t image_count[2];
    uint32_t image_name[2][VR_MAX_SWAPCHAIN_IMAGES];
    uint32_t acquired_index[2];
    int acquired[2];
    int released_once[2];       /* an image holds content, so the swapchain may be referenced */
    int stand_in_released[2];   /* the core released an image without content, for stand-in layers */

    /* frame loop */
    int frame_begun;            /* xrBeginFrame called, xrEndFrame pending */
    XrFrameState frame_state;
    int64_t last_wait_host_ns;  /* when xrWaitFrame last returned */
    int64_t cadence_ns;         /* how often xrWaitFrame returns (vr_note_wait) */
    int64_t wait_margin_ns;     /* how long before that xrWaitFrame is called (vr_note_wait) */
    m64p_vr_frame frame;        /* views from the last xrLocateViews */
    m64p_vr_submit last_submit; /* layers re-submitted on frames the plugin did not present */
    int have_last_submit;
    int picture_new;            /* pictures submitted since the last frame ended */
    uint64_t frames_ended;
    uint64_t frames_repeated;

    /* home pose: head centre and yaw, in the LOCAL reference space */
    int home_valid;
    XrPosef home;
    volatile int recenter_requested;
    uint64_t recenters;         /* homes set by a recenter, counted (the VR menu places itself again) */
    /* the head the pictures are rendered from (an agent's when it set one), LOCAL space */
    int head_valid;
    XrPosef head;

    struct vr_config cfg;

    int sim;                    /* simulated headset (vr_sim.c) instead of OpenXR */
    int have_actions;           /* the runtime gave the action functions */
};

extern struct vr_state g_vr;
extern struct vr_xr_functions g_xr;

/* vr_config.c */
void vr_config_load(struct vr_config *cfg);
int vr_config_reload_live(struct vr_config *cfg);
/* "A = A, B = B, Z = LeftTrigger, ...": the N64 inputs' bindings, for the log */
void vr_config_describe_mapping(const struct vr_config *cfg, char *text, size_t size);

/* vr_session.c */
/* An eye's swapchain may be named by a stand-in layer: an image of it was
 * released, by the plugin or else by the core now (an image without content,
 * outside any picture). 0 while the plugin holds an image of it. */
int vr_eye_stand_in_ready(int eye);

/* vr_views.c */
void vr_views_reset(void);
void vr_views_update(const XrView views[2], XrViewStateFlags flags);
XrPosef vr_screen_pose(void);

/* vr_gl.c */
int vr_gl_fill_binding(void *binding_storage, size_t storage_size, const void **binding_out);
void vr_gl_get_version(int *major, int *minor);
void vr_gl_flush(void);
void *vr_gl_current_context(void);   /* for logs: the GL context current now */
void vr_gl_disable_srgb_write(void);
int vr_gl_sim_create_textures(uint32_t *names, unsigned int count, unsigned int width, unsigned int height);
void vr_gl_sim_delete_textures(uint32_t *names, unsigned int count);
int vr_gl_sim_write_bmp(uint32_t name, unsigned int width, unsigned int height, const char *path);
int vr_gl_copy_image(uint32_t source, uint32_t *copy, unsigned int *copy_width, unsigned int *copy_height,
                     unsigned int width, unsigned int height);
/* A raw copy of a part of a 2D texture into another (glCopyImageSubData). */
int vr_gl_copy_region(uint32_t source, int source_x, int source_y, uint32_t destination, int destination_x,
                      int destination_y, unsigned int width, unsigned int height);
int vr_gl_read_rgba(uint32_t texture, void *pixels);
/* The area (x, y, width, height; GL's bottom-up rows) of a texture of
 * texture_width x texture_height, scaled down on the GPU to out_width x
 * out_height and read as RGBA rows bottom-up. */
int vr_gl_read_rgba_scaled(uint32_t texture, unsigned int texture_width, unsigned int texture_height,
                           int x, int y, int width, int height,
                           unsigned int out_width, unsigned int out_height, void *pixels);

/* vr_sim.c */
int vr_sim_requested(void);
m64p_error vr_sim_init(m64p_vr_swapchain_info *info);
void vr_sim_shutdown(void);
int vr_sim_wait_begin(void);
void vr_sim_end_frame(void);
m64p_error vr_sim_acquire(int eye, uint64_t *image);
m64p_error vr_sim_release(int eye);
m64p_error vr_sim_submit(const m64p_vr_submit *submit);
void vr_sim_hands(struct vr_hands *hands);

/* vr_input.c */
void vr_input_session_begin(void);  /* the session (or the simulated one) was created */
void vr_input_session_end(void);    /* ... is about to be destroyed */
void vr_input_instance_end(void);   /* the instance is destroyed, its actions with it */
void vr_input_profile_changed(void);
void vr_input_idle(void);           /* emulation is paused */
/* The controllers for the VR menu, read now (or within a millisecond): 0 when
 * they can't be read (not focused, no actions). */
int vr_input_menu_hands(struct vr_hands *hands);
/* The VR menu opened: the game's vibration stops. */
void vr_input_menu_opened(void);
/* A vibration of one hand (0 left, 1 right). */
void vr_input_pulse(int hand, float amplitude, int64_t duration_ns);

/* vr_menu.c: the frontend's menu in the headset (m64p_vr.h, VR_Menu*) */
void vr_menu_init(void);            /* CoreStartup */
void vr_menu_session_begin(void);   /* a session (or the simulated one) was created */
void vr_menu_session_end(void);     /* ... is about to be destroyed, the context current */
/* A headset frame was begun: the menu's input, the frontend's callback and
 * its drawing, before the frame ends. */
void vr_menu_frame(void);
/* The menu's composition layers for the frame being ended, after the game's
 * screen_quads quad layers (0 to 2: the flat screen's, from the eyes'
 * swapchains), stand-ins first for the screen quads not there (see
 * vr_end_frame). Returns how many were written (at most max). */
uint32_t vr_menu_layers(const XrCompositionLayerBaseHeader **layers, uint32_t max, uint32_t screen_quads);
/* The VR controllers are kept from the game: the menu is open. */
int vr_menu_withholds(void);
/* The game's view of the controllers, from a copy of the hands as read:
 * nothing while the menu is open; once it has closed, each input held then
 * (the click or button that closed it, a finger resting on a grip) stays
 * released for the game until the hand lets it go, and the others play at
 * once. */
void vr_menu_keep_from_game(struct vr_hands *hands);
/* A point of the open menu's canvas (pixels from the top left) in the LOCAL
 * space; 0 while the menu is closed. */
int vr_menu_canvas_point(float x, float y, XrVector3f *point);

/* vr_agent.c: the agent server's head, VR controller inputs, session
 * summary and eye picture copies (api/m64p_agent.h) */
void vr_agent_init(void);                   /* CoreStartup */
void vr_agent_session_begin(void);          /* a session (or the simulated one) was created */
void vr_agent_session_end(void);            /* ... is about to be destroyed, the context current */
void vr_agent_released(int eye, uint32_t image);    /* before the plugin's image of an eye is released */
void vr_agent_submitted(const m64p_vr_submit *submit);
void vr_agent_views_located(void);          /* g_vr.frame has new views */
/* The agent's head (1), or none (0). */
int vr_agent_head(float yaw_pitch_roll_deg[3], float position[3]);
/* Its rotation in the rig: Ry(-yaw) Rx(pitch) Rz(roll). */
XrQuaternionf vr_agent_rotation(const float yaw_pitch_roll_deg[3]);
/* The agent's VR controller inputs (1), or none (0). */
int vr_agent_hands(struct vr_hands *hands);
/* The agent's aim poses replace the hands' (1), or none (0). */
int vr_agent_aim(struct vr_hands *hands);
/* Agent_SetEyeCapture is on: copy pictures for the agent. */
int vr_agent_capturing(void);

/* vr_session.c */
int vr_xr_check(XrResult result, const char *what);
int64_t vr_host_time_ns(void);
void vr_sleep_ms(unsigned int ms);

#endif /* #define M64P_VR_INTERNAL_H */
