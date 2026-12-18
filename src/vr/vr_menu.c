/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_menu.c                                       *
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

/* The frontend's menu in the headset (api/m64p_vr.h, VR_Menu*), as in
 * DolphinXR: a panel 1.2 m x 0.9 m, placed 1.25 m in front of the head when
 * it opens (its yaw only), 0.12 m below the eyes, and used with the VR
 * controllers' lasers; a toast below the view for short notices while it is
 * closed.
 *
 * Once per headset frame (vr_service, after the frame was begun): the
 * controllers are read, the left thumbstick's click (the right one for a
 * left-handed player) opens or closes the menu and the left menu button
 * closes it; each laser is met with the panel; the
 * select presses (trigger, or A on the right hand), releases and thumbstick
 * scrolling are counted for the frontend, which turns them into its own
 * mouse; the frontend's callback runs, drawing into our image (a texture)
 * when the panel or the toast shows, whose canvas is then copied into the
 * panel's swapchain and its strips and ring into the pointers'. vr_end_frame
 * then adds the panel's quad layer, the laser beams (quads along each ray,
 * turned to face the eyes, textured from the strips) and the pick's ring, or
 * the toast's quad in the VIEW space; before them, stand-ins for the flat
 * screen's quads when it does not show, as SteamVR shows each place among the
 * quads from the swapchain that used it first (see vr_end_frame).
 *
 * While the menu is open, the game gets nothing from the VR controllers; once
 * it closes, only the inputs held then stay from the game, each until it is
 * released (vr_menu_keep_from_game, vr_input.c). While the frontend captures
 * them (VR_MenuSetCapture, to bind one), the menu takes nothing from them
 * either: no clicks, no scrolling, and it stays open.
 *
 * The frontend calls in from its own threads: the callback, the requests and
 * the state the agent reads are under a lock; everything else runs on the
 * emulation thread. */

#define M64P_CORE_PROTOTYPES 1
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef USE_SDL3
#include <SDL3/SDL.h>
typedef SDL_Mutex vr_menu_mutex;
#else
#include <SDL.h>
typedef SDL_mutex vr_menu_mutex;
#endif

#include "agent/agent.h"
#include "api/callbacks.h"
#include "api/m64p_agent.h"
#include "api/m64p_types.h"
#include "api/m64p_vr.h"

#include "vr_internal.h"

#define VR_MENU_WIDTH_M         1.2f
#define VR_MENU_DISTANCE_M      1.25f
#define VR_MENU_DROP_M          0.12f
#define VR_MENU_BEAM_WIDTH_M    0.006f
#define VR_MENU_FREE_LENGTH_M   1.0f    /* a laser pointing at nothing */
#define VR_MENU_RING_M          0.06f   /* the pick's ring, across */
#define VR_MENU_TOAST_WIDTH_M   0.5f
#define VR_MENU_TOAST_DISTANCE_M 1.1f
#define VR_MENU_TOAST_DROP_M    0.24f
#define VR_MENU_PRESS           0.6f    /* a trigger selects above this ... */
#define VR_MENU_RELEASE         0.45f   /* ... until it drops below this */
#define VR_MENU_SCROLL_DEADZONE 0.25f
#define VR_MENU_SCROLL_RATE     8.0f    /* wheel steps per second at full tilt */
#define VR_MENU_HELD            0.2f    /* a trigger or grip still counts as held above this */

static vr_menu_mutex *l_lock = NULL;

/* Under l_lock. */
static struct {
    m64p_vr_menu_callback callback;
    void *context;
    int request_open;           /* -1 none, 0 close, 1 open */
    int request_pick;           /* -1 none, 0 disarm, 1 arm */
    int request_capture;        /* -1 none, 0 off, 1 on */
    int toast_request;          /* toast_ms is new */
    unsigned int toast_ms;
    int pulse[2];
    float pulse_amplitude[2];
    unsigned int pulse_ms[2];
    m64p_agent_vr_menu published;
} l_shared;

/* A swapchain of the menu's (the runtime's images). */
struct vr_menu_swapchain {
    XrSwapchain handle;
    uint32_t count;
    uint32_t name[VR_MAX_SWAPCHAIN_IMAGES];
};

/* Emulation thread. */
static struct {
    int active;                 /* a session runs */
    int open;
    uint32_t open_serial;
    int pick_armed;
    int capture;                /* the frontend has the controllers (VR_MenuSetCapture) */
    int64_t toast_until_ns;
    int64_t last_ns;

    /* the panel, LOCAL space */
    XrPosef pose;
    float width, height, distance;
    uint64_t recenters;

    /* input */
    struct vr_hands hands;
    int readable;
    int previous_toggle, previous_close;
    int select_held[2];
    int select_armed[2];        /* released since the menu opened: presses count */
    int press_picked[2];        /* the held press picked: neither it nor its release is a click */
    /* inputs held when the menu closed, kept from the game until released */
    unsigned int kept_buttons;  /* VR_HAND_* */
    int kept_trigger[2], kept_grip[2];
    uint32_t presses[2], releases[2];
    float wheel[2];
    int hit[2];
    float hit_x[2], hit_y[2], hit_length[2];
    int pick_hand;
    uint32_t picks;
    float pick_u, pick_v;
    int pick_in_picture;
    int pick_end_valid;
    XrVector3f pick_end;

    /* the image: the frontend draws into the canvas texture (ours); with a
     * runtime, its parts are then copied into the panel's swapchain (the
     * canvas, the toast at its top left) and the pointers' (the beams'
     * strips, the pick's ring) */
    uint32_t canvas;
    int canvas_failed;
    int canvas_valid;           /* it holds the last image drawn (the agent reads it) */
    struct vr_menu_swapchain panel_sc, pointers_sc;
    int swapchains_failed;
    XrSpace view_space;
    int show_panel, show_toast;
    int drawn;                  /* this frame's panel (or toast) image holds what shows */
    int pointers_drawn;         /* ... and its pointers' */
    int copy_failed_logged;
    uint64_t drawn_count;

    /* this frame's layers: stand-ins for the flat screen's two, the panel
     * (or the toast), the ring and two beams */
    XrCompositionLayerQuad quads[6];
} l_menu;

static void lock(void)
{
    if (l_lock != NULL)
        SDL_LockMutex(l_lock);
}

static void unlock(void)
{
    if (l_lock != NULL)
        SDL_UnlockMutex(l_lock);
}

/* ----------------------------------------------------------------- math */

static XrVector3f v_make(float x, float y, float z)
{
    XrVector3f r = { x, y, z };
    return r;
}

static XrVector3f v_add(XrVector3f a, XrVector3f b) { return v_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static XrVector3f v_sub(XrVector3f a, XrVector3f b) { return v_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static XrVector3f v_scale(XrVector3f v, float s) { return v_make(v.x * s, v.y * s, v.z * s); }
static float v_dot(XrVector3f a, XrVector3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float v_length(XrVector3f v) { return sqrtf(v_dot(v, v)); }

static XrVector3f v_cross(XrVector3f a, XrVector3f b)
{
    return v_make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static XrVector3f v_normalize(XrVector3f v)
{
    const float n = v_length(v);
    return n > 1e-6f ? v_scale(v, 1.0f / n) : v;
}

static XrQuaternionf q_conj(XrQuaternionf q)
{
    XrQuaternionf r = { -q.x, -q.y, -q.z, q.w };
    return r;
}

/* v' = q v q* */
static XrVector3f q_rotate(XrQuaternionf q, XrVector3f v)
{
    const XrVector3f t = v_make(2.0f * (q.y * v.z - q.z * v.y), 2.0f * (q.z * v.x - q.x * v.z),
                                2.0f * (q.x * v.y - q.y * v.x));
    return v_make(v.x + q.w * t.x + (q.y * t.z - q.z * t.y),
                  v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
                  v.z + q.w * t.z + (q.x * t.y - q.y * t.x));
}

/* The rotation whose matrix columns are the unit axes x, y and z. */
static XrQuaternionf q_from_axes(XrVector3f x, XrVector3f y, XrVector3f z)
{
    const float trace = x.x + y.y + z.z;
    XrQuaternionf q;
    if (trace > 0.0f) {
        const float s = sqrtf(trace + 1.0f) * 2.0f;
        q.x = (y.z - z.y) / s; q.y = (z.x - x.z) / s; q.z = (x.y - y.x) / s; q.w = 0.25f * s;
    } else if (x.x > y.y && x.x > z.z) {
        const float s = sqrtf(1.0f + x.x - y.y - z.z) * 2.0f;
        q.x = 0.25f * s; q.y = (y.x + x.y) / s; q.z = (z.x + x.z) / s; q.w = (y.z - z.y) / s;
    } else if (y.y > z.z) {
        const float s = sqrtf(1.0f + y.y - x.x - z.z) * 2.0f;
        q.x = (y.x + x.y) / s; q.y = 0.25f * s; q.z = (z.y + y.z) / s; q.w = (z.x - x.z) / s;
    } else {
        const float s = sqrtf(1.0f + z.z - x.x - y.y) * 2.0f;
        q.x = (z.x + x.z) / s; q.y = (z.y + y.z) / s; q.z = 0.25f * s; q.w = (x.y - y.x) / s;
    }
    return q;
}

static XrVector3f aim_direction(const XrPosef *aim)
{
    return q_rotate(aim->orientation, v_make(0.0f, 0.0f, -1.0f));
}

/* The head's centre: the rendered head, else home. */
static XrVector3f head_centre(void)
{
    return g_vr.head_valid ? g_vr.head.position : g_vr.home.position;
}

/* --------------------------------------------------------------- panel */

static void place_panel(void)
{
    const XrPosef head = g_vr.head_valid ? g_vr.head : g_vr.home;
    const XrVector3f forward = q_rotate(head.orientation, v_make(0.0f, 0.0f, -1.0f));
    const float yaw = (fabsf(forward.x) < 1e-6f && fabsf(forward.z) < 1e-6f) ? 0.0f : atan2f(-forward.x, -forward.z);
    float distance = VR_MENU_DISTANCE_M;

    /* on the virtual screen, in front of it rather than in it */
    if (g_vr.have_last_submit && g_vr.last_submit.layer != M64VR_LAYER_PROJECTION) {
        distance = g_vr.cfg.screen_distance - 0.15f;
        if (distance > VR_MENU_DISTANCE_M) distance = VR_MENU_DISTANCE_M;
        if (distance < 0.5f) distance = 0.5f;
    }
    l_menu.pose.orientation.x = 0.0f;
    l_menu.pose.orientation.y = sinf(0.5f * yaw);
    l_menu.pose.orientation.z = 0.0f;
    l_menu.pose.orientation.w = cosf(0.5f * yaw);
    l_menu.pose.position = v_add(head.position, q_rotate(l_menu.pose.orientation, v_make(0.0f, -VR_MENU_DROP_M, -distance)));
    l_menu.width = VR_MENU_WIDTH_M;
    l_menu.height = VR_MENU_WIDTH_M * (float) M64VR_MENU_CANVAS_HEIGHT / (float) M64VR_MENU_CANVAS_WIDTH;
    l_menu.distance = distance;
    l_menu.recenters = g_vr.recenters;
}

int vr_menu_canvas_point(float x, float y, XrVector3f *point)
{
    XrVector3f local;
    if (!l_menu.active || !l_menu.open)
        return 0;
    local = v_make((x / (float) M64VR_MENU_CANVAS_WIDTH - 0.5f) * l_menu.width,
                   (0.5f - y / (float) M64VR_MENU_CANVAS_HEIGHT) * l_menu.height, 0.0f);
    *point = v_add(l_menu.pose.position, q_rotate(l_menu.pose.orientation, local));
    return 1;
}

/* Where a laser meets the panel's plane, in front of it: canvas pixels and
 * the distance along the laser. */
static int hit_panel(const XrPosef *aim, float *x, float *y, float *length)
{
    const XrQuaternionf to_local = q_conj(l_menu.pose.orientation);
    const XrVector3f origin = q_rotate(to_local, v_sub(aim->position, l_menu.pose.position));
    const XrVector3f direction = q_rotate(to_local, aim_direction(aim));
    float t, u, v;

    if (origin.z <= 0.0f || fabsf(direction.z) < 1e-6f)
        return 0;   /* behind the panel, or along it */
    t = -origin.z / direction.z;
    if (t <= 0.0f)
        return 0;
    u = (origin.x + t * direction.x) / l_menu.width + 0.5f;
    v = 0.5f - (origin.y + t * direction.y) / l_menu.height;
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
        return 0;
    *x = u * (float) M64VR_MENU_CANVAS_WIDTH;
    *y = v * (float) M64VR_MENU_CANVAS_HEIGHT;
    *length = t;
    return 1;
}

static float pick_length(void)
{
    return g_vr.cfg.screen_distance > 0.5f ? g_vr.cfg.screen_distance : 0.5f;
}

/* The pick's point in the left eye's last submitted picture. */
static int project_to_picture(XrVector3f point, float *u, float *v)
{
    const m64p_vr_view *view = &g_vr.last_submit.view[0];
    XrQuaternionf orientation;
    XrVector3f local;
    float tan_x, tan_y, left, right, up, down;

    if (!g_vr.have_last_submit || g_vr.last_submit.layer != M64VR_LAYER_PROJECTION)
        return 0;
    orientation.x = view->pose.qx; orientation.y = view->pose.qy;
    orientation.z = view->pose.qz; orientation.w = view->pose.qw;
    local = q_rotate(q_conj(orientation), v_sub(point, v_make(view->pose.px, view->pose.py, view->pose.pz)));
    if (!(local.z < -1e-4f))
        return 0;
    tan_x = local.x / -local.z;
    tan_y = local.y / -local.z;
    left = tanf(view->fov.left);
    right = tanf(view->fov.right);
    up = tanf(view->fov.up);
    down = tanf(view->fov.down);
    if (!(right > left) || !(up > down))
        return 0;
    *u = (tan_x - left) / (right - left);
    *v = (up - tan_y) / (up - down);
    return *u >= 0.0f && *u <= 1.0f && *v >= 0.0f && *v <= 1.0f;
}

/* ---------------------------------------------------------------- input */

static int select_pressed(int hand)
{
    const float threshold = l_menu.select_held[hand] ? VR_MENU_RELEASE : VR_MENU_PRESS;
    return l_menu.hands.trigger[hand] > threshold || (hand == 1 && (l_menu.hands.buttons & VR_HAND_A) != 0);
}

/* The inputs held now are kept from the game until released (none: open). */
static void keep_held(int keep)
{
    int hand;

    l_menu.kept_buttons = keep ? l_menu.hands.buttons : 0;
    for (hand = 0; hand < 2; ++hand) {
        l_menu.kept_trigger[hand] = keep && l_menu.hands.trigger[hand] > VR_MENU_HELD;
        l_menu.kept_grip[hand] = keep && l_menu.hands.grip[hand] > VR_MENU_HELD;
    }
}

static void set_open(int open)
{
    int hand;

    if (open == l_menu.open)
        return;
    l_menu.open = open;
    if (open) {
        ++l_menu.open_serial;
        place_panel();
        for (hand = 0; hand < 2; ++hand) {
            l_menu.select_held[hand] = 0;
            l_menu.press_picked[hand] = 0;
            l_menu.select_armed[hand] = !select_pressed(hand);
        }
        vr_input_menu_opened();
        DebugMessage(M64MSG_INFO, "VR: menu opened, %.2f m away", l_menu.distance);
    } else {
        for (hand = 0; hand < 2; ++hand) {
            if (l_menu.select_held[hand] && !l_menu.press_picked[hand])
                ++l_menu.releases[hand];
            l_menu.select_held[hand] = 0;
            l_menu.press_picked[hand] = 0;
            l_menu.hit[hand] = 0;
        }
        l_menu.pick_armed = 0;
        l_menu.pick_hand = -1;
        l_menu.pick_end_valid = 0;
        l_menu.capture = 0;
        DebugMessage(M64MSG_INFO, "VR: menu closed");
    }
    /* what closed it is still held: kept from the game until released, but
     * only that, so that a button grabbed right away plays */
    keep_held(!open);
}

/* The frontend takes the controllers (or gives them back): a select press
 * held now is released for it, and one held then counts no more. */
static void set_capture(int capture)
{
    int hand;

    if (capture == l_menu.capture)
        return;
    l_menu.capture = capture;
    for (hand = 0; hand < 2; ++hand) {
        if (l_menu.select_held[hand] && !l_menu.press_picked[hand])
            ++l_menu.releases[hand];
        l_menu.select_held[hand] = 0;
        l_menu.press_picked[hand] = 0;
        l_menu.select_armed[hand] = 0;
    }
    DebugMessage(M64MSG_VERBOSE, "VR: menu capture %s", capture ? "on" : "off");
}

static void pick(int hand)
{
    const XrPosef *aim = &l_menu.hands.aim[hand];
    const XrVector3f end = v_add(aim->position, v_scale(aim_direction(aim), pick_length()));
    float u = 0.0f, v = 0.0f;

    l_menu.pick_in_picture = project_to_picture(end, &u, &v);
    l_menu.pick_u = u;
    l_menu.pick_v = v;
    ++l_menu.picks;
    l_menu.pick_armed = 0;
    vr_input_pulse(hand, 0.5f, 30000000LL);
    DebugMessage(M64MSG_INFO, "VR: menu pick at %.3f, %.3f of the left eye's picture%s", u, v,
                 l_menu.pick_in_picture ? "" : " (outside it)");
}

static void update_input(float seconds)
{
    int toggle, close, toggle_pressed, close_pressed, hand;

    l_menu.readable = vr_input_menu_hands(&l_menu.hands);
    if (!l_menu.readable)
        memset(&l_menu.hands, 0, sizeof(l_menu.hands));

    toggle = (l_menu.hands.buttons & (g_vr.cfg.left_handed ? VR_HAND_RIGHT_STICK : VR_HAND_LEFT_STICK)) != 0;
    close = (l_menu.hands.buttons & VR_HAND_MENU) != 0;
    toggle_pressed = toggle && !l_menu.previous_toggle;
    close_pressed = close && !l_menu.previous_close;
    l_menu.previous_toggle = toggle;
    l_menu.previous_close = close;

    if (!l_menu.open) {
        lock();
        toggle_pressed = toggle_pressed && l_shared.callback != NULL;   /* a frontend draws it */
        unlock();
        if (toggle_pressed)
            set_open(1);
    } else if ((toggle_pressed || close_pressed) && !l_menu.capture) {
        set_open(0);
    }

    for (hand = 0; hand < 2; ++hand) {
        l_menu.hit[hand] = l_menu.open && l_menu.hands.aim_valid[hand]
                        && hit_panel(&l_menu.hands.aim[hand], &l_menu.hit_x[hand], &l_menu.hit_y[hand],
                                     &l_menu.hit_length[hand]);
    }

    /* the pick's beam: the right hand's when it points off the panel, else the left's */
    l_menu.pick_hand = -1;
    l_menu.pick_end_valid = 0;
    if (l_menu.open && l_menu.pick_armed) {
        for (hand = 1; hand >= 0; --hand) {
            if (l_menu.hands.aim_valid[hand] && !l_menu.hit[hand]) {
                const XrPosef *aim = &l_menu.hands.aim[hand];
                l_menu.pick_hand = hand;
                l_menu.pick_end = v_add(aim->position, v_scale(aim_direction(aim), pick_length()));
                l_menu.pick_end_valid = 1;
                break;
            }
        }
    }

    if (l_menu.open) {
        for (hand = 0; hand < 2; ++hand) {
            const int pressed = select_pressed(hand);
            if (l_menu.capture) {
                l_menu.select_armed[hand] = 0;  /* a press then is the frontend's */
                continue;
            }
            const float y = l_menu.hands.stick[hand][1];
            const float magnitude = (fabsf(y) - VR_MENU_SCROLL_DEADZONE) / (1.0f - VR_MENU_SCROLL_DEADZONE);

            if (!l_menu.select_armed[hand]) {
                l_menu.select_armed[hand] = !pressed;
            } else if (pressed != l_menu.select_held[hand]) {
                l_menu.select_held[hand] = pressed;
                if (pressed) {
                    /* off the panel while a pick is armed: it picks */
                    if (l_menu.pick_armed && l_menu.hands.aim_valid[hand] && !l_menu.hit[hand]) {
                        pick(hand);
                        l_menu.press_picked[hand] = 1;
                    } else {
                        ++l_menu.presses[hand];
                    }
                } else if (l_menu.press_picked[hand]) {
                    l_menu.press_picked[hand] = 0;
                } else {
                    ++l_menu.releases[hand];
                }
            }
            if (magnitude > 0.0f)
                l_menu.wheel[hand] += (y > 0.0f ? magnitude : -magnitude) * VR_MENU_SCROLL_RATE * seconds;
        }
    }
}

int vr_menu_withholds(void)
{
    return l_menu.active && l_menu.open;
}

void vr_menu_keep_from_game(struct vr_hands *hands)
{
    int hand;

    if (!l_menu.active)
        return;
    /* nothing while it is open (a mapping made then may still be read just
     * after it closes) */
    if (l_menu.open) {
        memset(hands, 0, sizeof(*hands));
        return;
    }
    /* let go of: the game has it again */
    l_menu.kept_buttons &= hands->buttons;
    hands->buttons &= ~l_menu.kept_buttons;
    for (hand = 0; hand < 2; ++hand) {
        l_menu.kept_trigger[hand] = l_menu.kept_trigger[hand] && hands->trigger[hand] > VR_MENU_HELD;
        l_menu.kept_grip[hand] = l_menu.kept_grip[hand] && hands->grip[hand] > VR_MENU_HELD;
        if (l_menu.kept_trigger[hand])
            hands->trigger[hand] = 0.0f;
        if (l_menu.kept_grip[hand])
            hands->grip[hand] = 0.0f;
    }
}

/* ---------------------------------------------------------------- image */

#define VR_MENU_POINTERS_WIDTH  (M64VR_MENU_IMAGE_WIDTH - M64VR_MENU_CANVAS_WIDTH)

/* A swapchain for the menu's layers, made with the session as the eyes' are;
 * the canvas's parts are copied into it each frame. */
static int create_swapchain(struct vr_menu_swapchain *sc, uint32_t width, uint32_t height, const char *name)
{
    XrSwapchainCreateInfo create_info;
    XrSwapchainImageOpenGLKHR images[VR_MAX_SWAPCHAIN_IMAGES];
    uint32_t count = 0, i;

    memset(sc, 0, sizeof(*sc));
    memset(&create_info, 0, sizeof(create_info));
    create_info.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    create_info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    create_info.format = g_vr.sc_format;
    create_info.sampleCount = 1;
    create_info.width = width;
    create_info.height = height;
    create_info.faceCount = 1;
    create_info.arraySize = 1;
    create_info.mipCount = 1;
    if (!vr_xr_check(g_xr.CreateSwapchain(g_vr.session, &create_info, &sc->handle), "xrCreateSwapchain (menu)")) {
        sc->handle = XR_NULL_HANDLE;
        return 0;
    }
    memset(images, 0, sizeof(images));
    for (i = 0; i < VR_MAX_SWAPCHAIN_IMAGES; ++i)
        images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR;
    if (!vr_xr_check(g_xr.EnumerateSwapchainImages(sc->handle, 0, &count, NULL), "xrEnumerateSwapchainImages (menu)")
        || count == 0 || count > VR_MAX_SWAPCHAIN_IMAGES
        || !vr_xr_check(g_xr.EnumerateSwapchainImages(sc->handle, count, &count, (XrSwapchainImageBaseHeader *) images),
                        "xrEnumerateSwapchainImages (menu)")) {
        g_xr.DestroySwapchain(sc->handle);
        sc->handle = XR_NULL_HANDLE;
        return 0;
    }
    sc->count = count;
    for (i = 0; i < count; ++i)
        sc->name[i] = images[i].image;
    DebugMessage(M64MSG_INFO, "VR: menu %s swapchain %ux%u, %u images (GL textures %u...), format 0x%llx",
                 name, width, height, count, sc->name[0], (unsigned long long) create_info.format);
    return 1;
}

static void destroy_swapchain(struct vr_menu_swapchain *sc)
{
    if (sc->handle != XR_NULL_HANDLE && g_xr.DestroySwapchain != NULL)
        g_xr.DestroySwapchain(sc->handle);
    memset(sc, 0, sizeof(*sc));
}

/* Copies the canvas's columns from x into the swapchain's next image (the
 * whole height, so rows stay where they were). 1 when the image shows it. */
static int copy_to_swapchain(struct vr_menu_swapchain *sc, int x, uint32_t width)
{
    XrSwapchainImageAcquireInfo acquire_info;
    XrSwapchainImageWaitInfo wait_info;
    XrSwapchainImageReleaseInfo release_info;
    uint32_t index = 0;
    int copied;

    if (sc->handle == XR_NULL_HANDLE || l_menu.canvas == 0)
        return 0;
    memset(&acquire_info, 0, sizeof(acquire_info));
    acquire_info.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    if (!vr_xr_check(g_xr.AcquireSwapchainImage(sc->handle, &acquire_info, &index), "xrAcquireSwapchainImage (menu)"))
        return 0;
    memset(&wait_info, 0, sizeof(wait_info));
    wait_info.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wait_info.timeout = XR_INFINITE_DURATION;
    copied = vr_xr_check(g_xr.WaitSwapchainImage(sc->handle, &wait_info), "xrWaitSwapchainImage (menu)")
             && index < sc->count
             && vr_gl_copy_region(l_menu.canvas, x, 0, sc->name[index], 0, 0, width, M64VR_MENU_IMAGE_HEIGHT);
    vr_gl_flush();
    memset(&release_info, 0, sizeof(release_info));
    release_info.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
    if (!vr_xr_check(g_xr.ReleaseSwapchainImage(sc->handle, &release_info), "xrReleaseSwapchainImage (menu)"))
        return 0;
    return copied;
}

/* -------------------------------------------------------------- session */

void vr_menu_init(void)
{
    if (l_lock == NULL)
        l_lock = SDL_CreateMutex();
}

static void publish(int callback)
{
    m64p_agent_vr_menu *p = &l_shared.published;
    int hand;

    memset(p, 0, sizeof(*p));
    p->size = sizeof(*p);
    p->callback = callback;
    p->open = l_menu.open;
    p->open_serial = l_menu.open_serial;
    p->toast = l_menu.show_toast;
    p->withheld = vr_menu_withholds();
    p->pick_armed = l_menu.pick_armed;
    p->pick_hand = l_menu.pick_hand;
    p->picks = l_menu.picks;
    p->pick_u = l_menu.pick_u;
    p->pick_v = l_menu.pick_v;
    p->pick_in_picture = l_menu.pick_in_picture;
    for (hand = 0; hand < 2; ++hand) {
        p->tracked[hand] = l_menu.hands.aim_valid[hand];
        p->on_panel[hand] = l_menu.hit[hand];
        p->x[hand] = l_menu.hit_x[hand];
        p->y[hand] = l_menu.hit_y[hand];
        p->presses[hand] = l_menu.presses[hand];
        p->releases[hand] = l_menu.releases[hand];
        p->wheel[hand] = l_menu.wheel[hand];
    }
    p->panel_width = l_menu.width;
    p->panel_height = l_menu.height;
    p->panel_distance = l_menu.distance;
    p->drawn = l_menu.drawn_count;
}

void vr_menu_session_begin(void)
{
    XrReferenceSpaceCreateInfo space_info;

    vr_menu_init();
    memset(&l_menu, 0, sizeof(l_menu));
    l_menu.pick_hand = -1;
    l_menu.active = 1;
    lock();
    l_shared.request_open = -1;
    l_shared.request_pick = -1;
    l_shared.request_capture = -1;
    l_shared.toast_request = 0;
    l_shared.pulse[0] = l_shared.pulse[1] = 0;
    publish(l_shared.callback != NULL);
    unlock();

    /* the toast follows the head */
    if (!g_vr.sim && g_vr.session != XR_NULL_HANDLE) {
        memset(&space_info, 0, sizeof(space_info));
        space_info.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
        space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        space_info.poseInReferenceSpace.orientation.w = 1.0f;
        if (!vr_xr_check(g_xr.CreateReferenceSpace(g_vr.session, &space_info, &l_menu.view_space),
                         "xrCreateReferenceSpace (VIEW)"))
            l_menu.view_space = XR_NULL_HANDLE;

        /* made now, outside the frames, as the eyes' are */
        if (!create_swapchain(&l_menu.panel_sc, M64VR_MENU_CANVAS_WIDTH, M64VR_MENU_IMAGE_HEIGHT, "panel")
            || !create_swapchain(&l_menu.pointers_sc, VR_MENU_POINTERS_WIDTH, M64VR_MENU_IMAGE_HEIGHT, "pointers")) {
            destroy_swapchain(&l_menu.panel_sc);
            destroy_swapchain(&l_menu.pointers_sc);
            l_menu.swapchains_failed = 1;
            DebugMessage(M64MSG_WARNING, "VR: no swapchains for the menu: it does not show in this session");
        }
    }
}

void vr_menu_session_end(void)
{
    m64p_vr_menu_callback callback;
    void *context;

    if (!l_menu.active)
        return;
    lock();
    callback = l_shared.callback;
    context = l_shared.context;
    unlock();
    /* the frontend lets its GL objects go while the context is current */
    if (callback != NULL) {
        m64p_vr_menu_frame frame;
        memset(&frame, 0, sizeof(frame));
        frame.size = sizeof(frame);
        frame.event = M64VR_MENU_SESSION_END;
        frame.pick_hand = -1;
        frame.time_ns = vr_host_time_ns();
        callback(context, &frame);
    }
    destroy_swapchain(&l_menu.panel_sc);
    destroy_swapchain(&l_menu.pointers_sc);
    if (l_menu.view_space != XR_NULL_HANDLE && g_xr.DestroySpace != NULL)
        g_xr.DestroySpace(l_menu.view_space);
    vr_gl_sim_delete_textures(&l_menu.canvas, 1);
    memset(&l_menu, 0, sizeof(l_menu));
    l_menu.pick_hand = -1;
    lock();
    memset(&l_shared.published, 0, sizeof(l_shared.published));
    unlock();
}

/* ---------------------------------------------------------------- frame */

void vr_menu_frame(void)
{
    const int64_t now = vr_host_time_ns();
    const int should_render = g_vr.sim || g_vr.frame_state.shouldRender;
    m64p_vr_menu_callback callback;
    void *context;
    int request_open, request_pick, request_capture, pulse[2], hand;
    float pulse_amplitude[2];
    unsigned int pulse_ms[2], toast_ms = 0;
    int toast_request;
    float seconds;
    m64p_vr_menu_frame frame;
    uint32_t texture = 0;

    if (!l_menu.active)
        return;
    seconds = l_menu.last_ns == 0 ? 0.0f : (float) (now - l_menu.last_ns) / 1e9f;
    if (seconds > 0.1f)
        seconds = 0.1f;
    l_menu.last_ns = now;

    lock();
    callback = l_shared.callback;
    context = l_shared.context;
    request_open = l_shared.request_open;
    request_pick = l_shared.request_pick;
    request_capture = l_shared.request_capture;
    toast_request = l_shared.toast_request;
    toast_ms = l_shared.toast_ms;
    for (hand = 0; hand < 2; ++hand) {
        pulse[hand] = l_shared.pulse[hand];
        pulse_amplitude[hand] = l_shared.pulse_amplitude[hand];
        pulse_ms[hand] = l_shared.pulse_ms[hand];
        l_shared.pulse[hand] = 0;
    }
    l_shared.request_open = -1;
    l_shared.request_pick = -1;
    l_shared.request_capture = -1;
    l_shared.toast_request = 0;
    unlock();

    if (toast_request)
        l_menu.toast_until_ns = toast_ms > 0 ? now + (int64_t) toast_ms * 1000000LL : 0;
    if (request_open == 1 && callback != NULL)
        set_open(1);
    else if (request_open == 0)
        set_open(0);
    if (l_menu.open && l_menu.recenters != g_vr.recenters)
        place_panel();  /* a recenter places it in front of the head again */
    if (request_pick >= 0)
        l_menu.pick_armed = l_menu.open && request_pick;
    if (request_capture >= 0)
        set_capture(l_menu.open && request_capture);

    update_input(seconds);
    for (hand = 0; hand < 2; ++hand) {
        if (pulse[hand])
            vr_input_pulse(hand, pulse_amplitude[hand], (int64_t) pulse_ms[hand] * 1000000LL);
    }

    l_menu.show_panel = l_menu.open;
    l_menu.show_toast = !l_menu.open && now < l_menu.toast_until_ns;
    l_menu.drawn = 0;
    l_menu.pointers_drawn = 0;

    if (callback != NULL) {
        if ((l_menu.show_panel || l_menu.show_toast) && should_render && !l_menu.swapchains_failed) {
            if (l_menu.canvas == 0 && !l_menu.canvas_failed
                && !vr_gl_sim_create_textures(&l_menu.canvas, 1, M64VR_MENU_IMAGE_WIDTH, M64VR_MENU_IMAGE_HEIGHT)) {
                vr_gl_sim_delete_textures(&l_menu.canvas, 1);
                l_menu.canvas_failed = 1;
                DebugMessage(M64MSG_WARNING, "VR: no texture for the menu: it does not show in this session");
            }
            texture = l_menu.canvas;
        }

        memset(&frame, 0, sizeof(frame));
        frame.size = sizeof(frame);
        frame.event = M64VR_MENU_FRAME;
        frame.texture = texture;
        frame.is_srgb = (uint32_t) g_vr.sc_srgb;
        frame.open = (uint32_t) l_menu.open;
        frame.open_serial = l_menu.open_serial;
        frame.toast = (uint32_t) l_menu.show_toast;
        frame.pick_armed = (uint32_t) l_menu.pick_armed;
        frame.pick_hand = l_menu.pick_hand;
        frame.picks = l_menu.picks;
        frame.pick_u = l_menu.pick_u;
        frame.pick_v = l_menu.pick_v;
        frame.pick_in_picture = (uint32_t) l_menu.pick_in_picture;
        frame.time_ns = now;
        for (hand = 0; hand < 2; ++hand) {
            frame.hand[hand].tracked = (uint32_t) l_menu.hands.aim_valid[hand];
            frame.hand[hand].on_panel = (uint32_t) l_menu.hit[hand];
            frame.hand[hand].x = l_menu.hit_x[hand];
            frame.hand[hand].y = l_menu.hit_y[hand];
            frame.hand[hand].presses = l_menu.presses[hand];
            frame.hand[hand].releases = l_menu.releases[hand];
            frame.hand[hand].wheel = l_menu.wheel[hand];
            frame.inputs.stick[hand][0] = l_menu.hands.stick[hand][0];
            frame.inputs.stick[hand][1] = l_menu.hands.stick[hand][1];
            frame.inputs.trigger[hand] = l_menu.hands.trigger[hand];
            frame.inputs.grip[hand] = l_menu.hands.grip[hand];
        }
        /* the same bits */
        frame.inputs.buttons = l_menu.hands.buttons & (M64VR_MENU_INPUT_A | M64VR_MENU_INPUT_B | M64VR_MENU_INPUT_MENU
                                                       | M64VR_MENU_INPUT_LEFT_STICK | M64VR_MENU_INPUT_X
                                                       | M64VR_MENU_INPUT_Y | M64VR_MENU_INPUT_RIGHT_STICK);
        frame.inputs.readable = (uint32_t) l_menu.readable;
        frame.capture = (uint32_t) l_menu.capture;
        callback(context, &frame);

        if (texture != 0) {
            l_menu.canvas_valid = 1;
            ++l_menu.drawn_count;
            if (g_vr.sim) {
                l_menu.drawn = 1;
                l_menu.pointers_drawn = l_menu.show_panel;
            } else {
                l_menu.drawn = copy_to_swapchain(&l_menu.panel_sc, 0, M64VR_MENU_CANVAS_WIDTH);
                l_menu.pointers_drawn = l_menu.show_panel
                                        && copy_to_swapchain(&l_menu.pointers_sc, M64VR_MENU_CANVAS_WIDTH,
                                                             VR_MENU_POINTERS_WIDTH);
                if (!l_menu.drawn && !l_menu.copy_failed_logged) {
                    l_menu.copy_failed_logged = 1;
                    DebugMessage(M64MSG_WARNING, "VR: the menu's image could not be copied for the headset");
                }
            }
        }
    }

    lock();
    publish(callback != NULL);
    unlock();
}

/* ---------------------------------------------------------------- layers */

/* An OpenGL image's rectangles start at its lower left, its first row in
 * memory: the image's top `height` rows, as the frontend draws it (as on a
 * GL screen, the canvas's top row last), start that far up. */
static int32_t top_rows(int32_t height)
{
    return M64VR_MENU_IMAGE_HEIGHT - height;
}

static XrCompositionLayerQuad make_quad(XrSwapchain swapchain, XrSpace space, int32_t x, int32_t y, int32_t width,
                                        int32_t height)
{
    XrCompositionLayerQuad quad;
    memset(&quad, 0, sizeof(quad));
    quad.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
    /* drawn premultiplied over transparent black */
    quad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    quad.space = space;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = swapchain;
    quad.subImage.imageRect.offset.x = x;
    quad.subImage.imageRect.offset.y = y;
    quad.subImage.imageRect.extent.width = width;
    quad.subImage.imageRect.extent.height = height;
    quad.subImage.imageArrayIndex = 0;
    return quad;
}

/* A beam along a laser, turned about it to face the eyes: the strip's top
 * is its far end. */
static XrCompositionLayerQuad make_beam(const XrPosef *aim, float length, int style)
{
    const XrVector3f direction = aim_direction(aim);
    const XrVector3f centre = v_add(aim->position, v_scale(direction, 0.5f * length));
    const XrVector3f to_eye = v_sub(head_centre(), centre);
    XrVector3f z = v_sub(to_eye, v_scale(direction, v_dot(to_eye, direction)));
    XrVector3f x;
    XrCompositionLayerQuad quad = make_quad(l_menu.pointers_sc.handle, g_vr.local_space,
                                            style * M64VR_MENU_STRIP_WIDTH, 0,
                                            M64VR_MENU_STRIP_WIDTH, M64VR_MENU_IMAGE_HEIGHT);

    if (v_length(z) < 1e-5f)
        z = v_cross(direction, fabsf(direction.y) < 0.9f ? v_make(0.0f, 1.0f, 0.0f) : v_make(1.0f, 0.0f, 0.0f));
    z = v_normalize(z);
    x = v_cross(direction, z);
    quad.pose.orientation = q_from_axes(x, direction, z);
    quad.pose.position = centre;
    quad.size.width = VR_MENU_BEAM_WIDTH_M;
    quad.size.height = length;
    return quad;
}

/* The pick's ring at the end of its beam, facing the eyes. */
static XrCompositionLayerQuad make_ring(XrVector3f at)
{
    XrVector3f z = v_normalize(v_sub(head_centre(), at));
    XrVector3f x = v_cross(v_make(0.0f, 1.0f, 0.0f), z);
    XrVector3f y;
    XrCompositionLayerQuad quad = make_quad(l_menu.pointers_sc.handle, g_vr.local_space,
                                            2 * M64VR_MENU_STRIP_WIDTH, top_rows(M64VR_MENU_RING_SIZE),
                                            M64VR_MENU_RING_SIZE, M64VR_MENU_RING_SIZE);

    x = v_length(x) < 1e-5f ? v_make(1.0f, 0.0f, 0.0f) : v_normalize(x);
    y = v_cross(z, x);
    quad.pose.orientation = q_from_axes(x, y, z);
    quad.pose.position = at;
    quad.size.width = quad.size.height = VR_MENU_RING_M;
    return quad;
}

/* A stand-in for a quad of the flat screen's, from that eye's swapchain: a
 * centimetre square, ten metres behind the head (or a kilometre below), so
 * it never shows. */
static XrCompositionLayerQuad make_stand_in(int eye)
{
    const int in_view = l_menu.view_space != XR_NULL_HANDLE;
    XrCompositionLayerQuad quad = make_quad(g_vr.swapchain[eye], in_view ? l_menu.view_space : g_vr.local_space,
                                            0, 0, 16, 16);

    quad.layerFlags = 0;
    quad.pose.orientation.w = 1.0f;
    quad.pose.position = in_view ? v_make(0.0f, 0.0f, 10.0f) : v_make(0.0f, -1000.0f, 0.0f);
    quad.size.width = quad.size.height = 0.01f;
    return quad;
}

uint32_t vr_menu_layers(const XrCompositionLayerBaseHeader **layers, uint32_t max, uint32_t screen_quads)
{
    const int shows_toast = !l_menu.show_panel && l_menu.show_toast && l_menu.view_space != XR_NULL_HANDLE;
    uint32_t count = 0;
    int hand, eye;

    if (!l_menu.active || !l_menu.drawn || g_vr.sim || l_menu.panel_sc.handle == XR_NULL_HANDLE)
        return 0;
    if (!l_menu.show_panel && !shows_toast)
        return 0;

    /* the panel's place among the quads is always the third (vr_end_frame) */
    for (eye = (int) screen_quads; eye < 2; ++eye) {
        if (!vr_eye_stand_in_ready(eye))
            return 0;
        l_menu.quads[count++] = make_stand_in(eye);
    }

    if (l_menu.show_panel) {
        XrCompositionLayerQuad *panel = &l_menu.quads[count];
        *panel = make_quad(l_menu.panel_sc.handle, g_vr.local_space, 0, 0, M64VR_MENU_CANVAS_WIDTH,
                           M64VR_MENU_CANVAS_HEIGHT);
        panel->pose = l_menu.pose;
        panel->size.width = l_menu.width;
        panel->size.height = l_menu.height;
        ++count;
        /* the beams and the ring, from their own image */
        if (l_menu.pointers_drawn && l_menu.pick_end_valid)
            l_menu.quads[count++] = make_ring(l_menu.pick_end);
        for (hand = 0; hand < 2 && l_menu.pointers_drawn; ++hand) {
            float length = VR_MENU_FREE_LENGTH_M;
            int style = 0;
            if (!l_menu.hands.aim_valid[hand])
                continue;
            if (l_menu.hit[hand]) {
                length = l_menu.hit_length[hand];
            } else if (l_menu.pick_hand == hand) {
                length = pick_length();
                style = 1;
            }
            l_menu.quads[count++] = make_beam(&l_menu.hands.aim[hand], length, style);
        }
    } else if (shows_toast) {
        XrCompositionLayerQuad *toast = &l_menu.quads[count];
        *toast = make_quad(l_menu.panel_sc.handle, l_menu.view_space, 0, top_rows(M64VR_MENU_TOAST_HEIGHT),
                           M64VR_MENU_TOAST_WIDTH, M64VR_MENU_TOAST_HEIGHT);
        toast->pose.orientation.w = 1.0f;
        toast->pose.position = v_make(0.0f, -VR_MENU_TOAST_DROP_M, -VR_MENU_TOAST_DISTANCE_M);
        toast->size.width = VR_MENU_TOAST_WIDTH_M;
        toast->size.height = VR_MENU_TOAST_WIDTH_M * (float) M64VR_MENU_TOAST_HEIGHT / (float) M64VR_MENU_TOAST_WIDTH;
        ++count;
    }

    if (count > max)
        count = max;
    for (hand = 0; hand < (int) count; ++hand)
        layers[hand] = (const XrCompositionLayerBaseHeader *) &l_menu.quads[hand];
    return count;
}

/* ------------------------------------------------------------- exports */

EXPORT m64p_error CALL VR_MenuSetCallback(m64p_vr_menu_callback callback, void *context)
{
    vr_menu_init();
    lock();
    l_shared.callback = callback;
    l_shared.context = callback != NULL ? context : NULL;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_MenuSetOpen(int open)
{
    vr_menu_init();
    lock();
    l_shared.request_open = open ? 1 : 0;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_MenuSetPick(int armed)
{
    vr_menu_init();
    lock();
    l_shared.request_pick = armed ? 1 : 0;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_MenuShowToast(unsigned int ms)
{
    vr_menu_init();
    if (ms > 60000)
        ms = 60000;
    lock();
    l_shared.toast_request = 1;
    l_shared.toast_ms = ms;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_MenuPulse(int hand, float amplitude, unsigned int ms)
{
    if (hand < 0 || hand > 1)
        return M64ERR_INPUT_ASSERT;
    vr_menu_init();
    if (!(amplitude >= 0.0f))
        amplitude = 0.0f;
    if (amplitude > 1.0f)
        amplitude = 1.0f;
    if (ms > 1000)
        ms = 1000;
    lock();
    l_shared.pulse[hand] = 1;
    l_shared.pulse_amplitude[hand] = amplitude;
    l_shared.pulse_ms[hand] = ms;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_MenuSetCapture(int on)
{
    vr_menu_init();
    lock();
    l_shared.request_capture = on ? 1 : 0;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_GetVRMenu(m64p_agent_vr_menu *menu)
{
    if (menu == NULL || menu->size < sizeof(m64p_agent_vr_menu))
        return M64ERR_INPUT_ASSERT;
    vr_menu_init();
    lock();
    *menu = l_shared.published;
    menu->callback = l_shared.callback != NULL;
    unlock();
    menu->size = sizeof(m64p_agent_vr_menu);
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_ReadVRMenu(void *pixels, size_t size, int *width, int *height)
{
    const size_t needed = (size_t) M64VR_MENU_IMAGE_WIDTH * M64VR_MENU_IMAGE_HEIGHT * 4;
    uint32_t texture;

    if (width == NULL || height == NULL)
        return M64ERR_INPUT_ASSERT;
    if (!agent_in_tick())
        return M64ERR_INVALID_STATE;    /* the context is current on the emulation thread */
    texture = l_menu.canvas;
    if (!l_menu.active || !l_menu.canvas_valid || texture == 0)
        return M64ERR_NOT_INIT;         /* nothing drawn yet */
    *width = M64VR_MENU_IMAGE_WIDTH;
    *height = M64VR_MENU_IMAGE_HEIGHT;
    if (pixels == NULL)
        return M64ERR_SUCCESS;
    if (size < needed)
        return M64ERR_INPUT_INVALID;
    return vr_gl_read_rgba(texture, pixels) ? M64ERR_SUCCESS : M64ERR_SYSTEM_FAIL;
}
