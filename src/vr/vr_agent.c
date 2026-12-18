/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_agent.c                                      *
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

/* The VR side of the frontend's agent server (api/m64p_agent.h): the
 * agent's own head and VR controller inputs in place of the tracked ones, a
 * summary of the session, and copies of the eye pictures for screenshots.
 *
 * The server sets the head and inputs and reads the summary from its own
 * threads, so those are under a lock; the emulation thread reads them once
 * per headset frame or controller poll. The copies are made and read on
 * the emulation thread, which owns the plugin's context: each eye image is
 * copied before the plugin releases it, and the copies of both eyes become
 * the captured picture when the plugin submits them. */

#define M64P_CORE_PROTOTYPES 1
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef USE_SDL3
#include <SDL3/SDL.h>
typedef SDL_Mutex vr_agent_mutex;
#else
#include <SDL.h>
typedef SDL_mutex vr_agent_mutex;
#endif

#include "agent/agent.h"
#include "api/m64p_agent.h"
#include "api/m64p_types.h"

#include "vr_internal.h"

/* Made at CoreStartup and kept: the server may call in at any time. */
static vr_agent_mutex *l_lock = NULL;

/* Under l_lock. */
static struct {
    int head_set;
    m64p_agent_head head;
    int hands_set;
    m64p_agent_hands hands;
    int aim_set;
    m64p_agent_aim aim;
    int64_t capture_until_ns;   /* copy the eye pictures until then */
    m64p_agent_vr_info info;    /* the summary, but for the state and the agent's settings */
} l_shared;

/* Emulation thread only. */
static struct {
    uint32_t copy[2];               /* each eye's last copied image */
    unsigned int width[2], height[2];
    int copied[2];                  /* since the last submission */
    /* the last submission whose images were copied */
    int valid;
    int layer;
    m64p_vr_rect rect[2];
    int source[2];                  /* the copy each eye sees: the left one for both in a mono quad */
    uint64_t picture;
} l_eyes;

static const float l_deg = 0.017453293f;

static float clampf(float value, float lo, float hi)
{
    if (!(value == value))
        return 0.0f;
    return value < lo ? lo : (value > hi ? hi : value);
}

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

static int capturing(void)
{
    int64_t until;
    lock();
    until = l_shared.capture_until_ns;
    unlock();
    return until != 0 && vr_host_time_ns() < until;
}

int vr_agent_capturing(void)
{
    return capturing();
}

void vr_agent_init(void)
{
    if (l_lock == NULL)
        l_lock = SDL_CreateMutex();
}

/* ------------------------------------------------------------ session */

void vr_agent_session_begin(void)
{
    memset(&l_eyes, 0, sizeof(l_eyes));
    lock();
    memset(&l_shared.info, 0, sizeof(l_shared.info));
    l_shared.info.size = sizeof(l_shared.info);
    l_shared.info.simulated = g_vr.sim;
    l_shared.info.image_width = g_vr.sc_width;
    l_shared.info.image_height = g_vr.sc_height;
    l_shared.info.tracking_mode = g_vr.cfg.tracking_mode;
    l_shared.info.controller_port = g_vr.cfg.controller_port;
    unlock();
}

void vr_agent_session_end(void)
{
    vr_gl_sim_delete_textures(l_eyes.copy, 2);
    memset(&l_eyes, 0, sizeof(l_eyes));
    lock();
    memset(&l_shared.info, 0, sizeof(l_shared.info));
    unlock();
}

void vr_agent_released(int eye, uint32_t image)
{
    if (eye < 0 || eye > 1 || !capturing())
        return;
    l_eyes.copied[eye] = vr_gl_copy_image(image, &l_eyes.copy[eye], &l_eyes.width[eye], &l_eyes.height[eye],
                                          g_vr.sc_width, g_vr.sc_height);
}

static m64p_vr_rect clip_rect(m64p_vr_rect rect, unsigned int width, unsigned int height)
{
    if (rect.width <= 0 || rect.height <= 0) {
        rect.x = rect.y = 0;
        rect.width = (int32_t) width;
        rect.height = (int32_t) height;
    }
    if (rect.x < 0) { rect.width += rect.x; rect.x = 0; }
    if (rect.y < 0) { rect.height += rect.y; rect.y = 0; }
    if (rect.x + rect.width > (int32_t) width) rect.width = (int32_t) width - rect.x;
    if (rect.y + rect.height > (int32_t) height) rect.height = (int32_t) height - rect.y;
    if (rect.width < 0) rect.width = 0;
    if (rect.height < 0) rect.height = 0;
    return rect;
}

void vr_agent_submitted(const m64p_vr_submit *submit)
{
    const int mono = submit->layer == M64VR_LAYER_QUAD_MONO;
    const int complete = l_eyes.copied[0] && (mono || l_eyes.copied[1]);
    uint64_t pictures;
    int eye;

    lock();
    pictures = ++l_shared.info.pictures;
    l_shared.info.layer = (int) submit->layer;
    unlock();

    if (submit->layer == M64VR_LAYER_NONE || !complete) {
        l_eyes.copied[0] = l_eyes.copied[1] = 0;
        return;
    }
    for (eye = 0; eye < 2; ++eye) {
        const int source = mono ? 0 : eye;
        l_eyes.source[eye] = source;
        l_eyes.rect[eye] = clip_rect(submit->rect[source], l_eyes.width[source], l_eyes.height[source]);
    }
    l_eyes.layer = (int) submit->layer;
    l_eyes.picture = pictures;
    l_eyes.valid = 1;
    l_eyes.copied[0] = l_eyes.copied[1] = 0;

    lock();
    l_shared.info.captured = pictures;
    l_shared.info.captured_frame_id = submit->frame_id;
    unlock();
}

/* --------------------------------------------------------------- head */

static XrQuaternionf quat_mul(XrQuaternionf a, XrQuaternionf b)
{
    XrQuaternionf r;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return r;
}

static XrVector3f quat_rotate(XrQuaternionf q, XrVector3f v)
{
    const XrVector3f t = {
        2.0f * (q.y * v.z - q.z * v.y),
        2.0f * (q.z * v.x - q.x * v.z),
        2.0f * (q.x * v.y - q.y * v.x)
    };
    XrVector3f r;
    r.x = v.x + q.w * t.x + (q.y * t.z - q.z * t.y);
    r.y = v.y + q.w * t.y + (q.z * t.x - q.x * t.z);
    r.z = v.z + q.w * t.z + (q.x * t.y - q.y * t.x);
    return r;
}

/* The head from home in the rig views: the eyes' midpoint and mean rotation,
 * as yaw (positive right), pitch (positive up) and roll (positive left). */
static void rig_head(m64p_agent_head *head)
{
    const m64p_vr_pose *l = &g_vr.frame.rig[0].pose;
    const m64p_vr_pose *r = &g_vr.frame.rig[1].pose;
    const float s = (l->qx * r->qx + l->qy * r->qy + l->qz * r->qz + l->qw * r->qw) < 0.0f ? -1.0f : 1.0f;
    XrQuaternionf q = { l->qx + s * r->qx, l->qy + s * r->qy, l->qz + s * r->qz, l->qw + s * r->qw };
    const float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    const XrVector3f ahead = { 0.0f, 0.0f, -1.0f }, right = { 1.0f, 0.0f, 0.0f }, up = { 0.0f, 1.0f, 0.0f };
    XrVector3f f, rt, u;

    if (n > 1e-6f) {
        q.x /= n; q.y /= n; q.z /= n; q.w /= n;
    } else {
        q.x = q.y = q.z = 0.0f; q.w = 1.0f;
    }
    f = quat_rotate(q, ahead);
    rt = quat_rotate(q, right);
    u = quat_rotate(q, up);
    head->yaw_deg = (fabsf(f.x) < 1e-6f && fabsf(f.z) < 1e-6f) ? 0.0f : atan2f(f.x, -f.z) / l_deg;
    head->pitch_deg = asinf(f.y < -1.0f ? -1.0f : (f.y > 1.0f ? 1.0f : f.y)) / l_deg;
    head->roll_deg = atan2f(rt.y, u.y) / l_deg;
    head->x = 0.5f * (l->px + r->px);
    head->y = 0.5f * (l->py + r->py);
    head->z = 0.5f * (l->pz + r->pz);
}

void vr_agent_views_located(void)
{
    m64p_agent_head head;
    int eye;

    rig_head(&head);
    lock();
    l_shared.info.head_valid = (g_vr.frame.flags & M64VR_FRAME_ORIENTATION_VALID) != 0;
    l_shared.info.head = head;
    for (eye = 0; eye < 2; ++eye) {
        const m64p_vr_fov *fov = &g_vr.frame.rig[eye].fov;
        l_shared.info.fov_deg[eye][0] = fov->left / l_deg;
        l_shared.info.fov_deg[eye][1] = fov->right / l_deg;
        l_shared.info.fov_deg[eye][2] = fov->up / l_deg;
        l_shared.info.fov_deg[eye][3] = fov->down / l_deg;
    }
    l_shared.info.frames = g_vr.frames_ended;
    l_shared.info.frame_id = g_vr.frame.frame_id;
    l_shared.info.tracking_mode = g_vr.cfg.tracking_mode;
    unlock();
}

int vr_agent_head(float yaw_pitch_roll_deg[3], float position[3])
{
    int set;
    lock();
    set = l_shared.head_set;
    if (set) {
        yaw_pitch_roll_deg[0] = l_shared.head.yaw_deg;
        yaw_pitch_roll_deg[1] = l_shared.head.pitch_deg;
        yaw_pitch_roll_deg[2] = l_shared.head.roll_deg;
        position[0] = l_shared.head.x;
        position[1] = l_shared.head.y;
        position[2] = l_shared.head.z;
    }
    unlock();
    return set;
}

/* Yaw about +Y (positive turns right, so -yaw), then pitch about +X, then
 * roll about +Z: Ry(-yaw) Rx(pitch) Rz(roll). */
XrQuaternionf vr_agent_rotation(const float yaw_pitch_roll_deg[3])
{
    const float y = -0.5f * yaw_pitch_roll_deg[0] * l_deg;
    const float p = 0.5f * yaw_pitch_roll_deg[1] * l_deg;
    const float r = 0.5f * yaw_pitch_roll_deg[2] * l_deg;
    const XrQuaternionf yaw = { 0.0f, sinf(y), 0.0f, cosf(y) };
    const XrQuaternionf pitch = { sinf(p), 0.0f, 0.0f, cosf(p) };
    const XrQuaternionf roll = { 0.0f, 0.0f, sinf(r), cosf(r) };
    return quat_mul(quat_mul(yaw, pitch), roll);
}

/* ------------------------------------------------------------ controls */

int vr_agent_hands(struct vr_hands *hands)
{
    int set;
    lock();
    set = l_shared.hands_set;
    if (set) {
        memcpy(hands->stick, l_shared.hands.stick, sizeof(hands->stick));
        memcpy(hands->trigger, l_shared.hands.trigger, sizeof(hands->trigger));
        memcpy(hands->grip, l_shared.hands.grip, sizeof(hands->grip));
        hands->buttons = 0;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_A) hands->buttons |= VR_HAND_A;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_B) hands->buttons |= VR_HAND_B;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_MENU) hands->buttons |= VR_HAND_MENU;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_LEFT_STICK) hands->buttons |= VR_HAND_LEFT_STICK;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_X) hands->buttons |= VR_HAND_X;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_Y) hands->buttons |= VR_HAND_Y;
        if (l_shared.hands.buttons & M64P_AGENT_HAND_RIGHT_STICK) hands->buttons |= VR_HAND_RIGHT_STICK;
        hands->aim_valid[0] = hands->aim_valid[1] = 0;  /* the tracked ones, or the agent's aim */
    }
    unlock();
    return set;
}

/* An aim of the agent's: its position from home, and its angles or the
 * direction to a point of the menu's canvas. */
int vr_agent_aim(struct vr_hands *hands)
{
    m64p_agent_aim aim;
    int set, hand;

    lock();
    set = l_shared.aim_set;
    aim = l_shared.aim;
    unlock();
    if (!set)
        return 0;

    for (hand = 0; hand < 2; ++hand) {
        const m64p_agent_head *pose = &aim.pose[hand];
        const float angles[3] = { pose->yaw_deg, pose->pitch_deg, pose->roll_deg };
        XrVector3f from_home, position, target;

        hands->aim_valid[hand] = 0;
        if (!aim.valid[hand] || !g_vr.home_valid)
            continue;
        from_home.x = pose->x; from_home.y = pose->y; from_home.z = pose->z;
        position = quat_rotate(g_vr.home.orientation, from_home);
        position.x += g_vr.home.position.x;
        position.y += g_vr.home.position.y;
        position.z += g_vr.home.position.z;
        hands->aim[hand].position = position;
        if (aim.at_canvas[hand]) {
            float dx, dy, dz, horizontal, yaw, pitch;
            XrQuaternionf q_yaw, q_pitch;
            if (!vr_menu_canvas_point(aim.canvas_x[hand], aim.canvas_y[hand], &target))
                continue;
            /* -Z toward the point: yaw about +Y, then pitch about +X */
            dx = target.x - position.x;
            dy = target.y - position.y;
            dz = target.z - position.z;
            horizontal = sqrtf(dx * dx + dz * dz);
            yaw = atan2f(-dx, -dz);
            pitch = atan2f(dy, horizontal);
            q_yaw.x = 0.0f; q_yaw.y = sinf(0.5f * yaw); q_yaw.z = 0.0f; q_yaw.w = cosf(0.5f * yaw);
            q_pitch.x = sinf(0.5f * pitch); q_pitch.y = 0.0f; q_pitch.z = 0.0f; q_pitch.w = cosf(0.5f * pitch);
            hands->aim[hand].orientation = quat_mul(q_yaw, q_pitch);
        } else {
            hands->aim[hand].orientation = quat_mul(g_vr.home.orientation, vr_agent_rotation(angles));
        }
        hands->aim_valid[hand] = 1;
    }
    return 1;
}

/* ------------------------------------------------------------- exports */

EXPORT m64p_error CALL Agent_SetVRHead(const m64p_agent_head *head)
{
    if (l_lock == NULL)
        return M64ERR_NOT_INIT;
    lock();
    l_shared.head_set = head != NULL;
    if (head != NULL) {
        l_shared.head.yaw_deg = clampf(head->yaw_deg, -180.0f, 180.0f);
        l_shared.head.pitch_deg = clampf(head->pitch_deg, -89.0f, 89.0f);
        l_shared.head.roll_deg = clampf(head->roll_deg, -180.0f, 180.0f);
        l_shared.head.x = clampf(head->x, -10.0f, 10.0f);
        l_shared.head.y = clampf(head->y, -10.0f, 10.0f);
        l_shared.head.z = clampf(head->z, -10.0f, 10.0f);
    }
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_SetVRHands(const m64p_agent_hands *hands)
{
    int hand;

    if (l_lock == NULL)
        return M64ERR_NOT_INIT;
    lock();
    l_shared.hands_set = hands != NULL;
    if (hands != NULL) {
        for (hand = 0; hand < 2; ++hand) {
            l_shared.hands.stick[hand][0] = clampf(hands->stick[hand][0], -1.0f, 1.0f);
            l_shared.hands.stick[hand][1] = clampf(hands->stick[hand][1], -1.0f, 1.0f);
            l_shared.hands.trigger[hand] = clampf(hands->trigger[hand], 0.0f, 1.0f);
            l_shared.hands.grip[hand] = clampf(hands->grip[hand], 0.0f, 1.0f);
        }
        l_shared.hands.buttons = hands->buttons & (M64P_AGENT_HAND_A | M64P_AGENT_HAND_B | M64P_AGENT_HAND_MENU
                                                   | M64P_AGENT_HAND_LEFT_STICK | M64P_AGENT_HAND_X
                                                   | M64P_AGENT_HAND_Y | M64P_AGENT_HAND_RIGHT_STICK);
    }
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_SetVRAim(const m64p_agent_aim *aim)
{
    int hand;

    if (l_lock == NULL)
        return M64ERR_NOT_INIT;
    if (aim != NULL && aim->size < sizeof(m64p_agent_aim))
        return M64ERR_INPUT_ASSERT;
    lock();
    l_shared.aim_set = aim != NULL;
    if (aim != NULL) {
        memset(&l_shared.aim, 0, sizeof(l_shared.aim));
        l_shared.aim.size = sizeof(l_shared.aim);
        for (hand = 0; hand < 2; ++hand) {
            l_shared.aim.valid[hand] = aim->valid[hand] != 0;
            l_shared.aim.pose[hand].yaw_deg = clampf(aim->pose[hand].yaw_deg, -180.0f, 180.0f);
            l_shared.aim.pose[hand].pitch_deg = clampf(aim->pose[hand].pitch_deg, -89.0f, 89.0f);
            l_shared.aim.pose[hand].roll_deg = clampf(aim->pose[hand].roll_deg, -180.0f, 180.0f);
            l_shared.aim.pose[hand].x = clampf(aim->pose[hand].x, -10.0f, 10.0f);
            l_shared.aim.pose[hand].y = clampf(aim->pose[hand].y, -10.0f, 10.0f);
            l_shared.aim.pose[hand].z = clampf(aim->pose[hand].z, -10.0f, 10.0f);
            l_shared.aim.at_canvas[hand] = aim->at_canvas[hand] != 0;
            l_shared.aim.canvas_x[hand] = clampf(aim->canvas_x[hand], -10000.0f, 10000.0f);
            l_shared.aim.canvas_y[hand] = clampf(aim->canvas_y[hand], -10000.0f, 10000.0f);
        }
    }
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_GetVRInfo(m64p_agent_vr_info *info)
{
    if (info == NULL || info->size < sizeof(m64p_agent_vr_info))
        return M64ERR_INPUT_ASSERT;
    lock();
    *info = l_shared.info;
    info->agent_head = l_shared.head_set;
    info->agent_hands = l_shared.hands_set;
    unlock();
    info->size = sizeof(m64p_agent_vr_info);
    info->state = (int) VR_GetState();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_SetEyeCapture(int seconds)
{
    if (l_lock == NULL)
        return M64ERR_NOT_INIT;
    if (seconds > 3600)
        seconds = 3600;
    lock();
    l_shared.capture_until_ns = seconds > 0 ? vr_host_time_ns() + (int64_t) seconds * 1000000000LL : 0;
    unlock();
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL Agent_ReadEye(int eye, void *pixels, size_t size, m64p_agent_eye_info *info)
{
    const m64p_vr_rect *rect;
    unsigned char *whole, *out;
    size_t row, whole_size;
    int source, y, ok;

    if (eye < 0 || eye > 1 || info == NULL || info->size < sizeof(m64p_agent_eye_info))
        return M64ERR_INPUT_ASSERT;
    if (!agent_in_tick())
        return M64ERR_INVALID_STATE;    /* the context is current on the emulation thread */
    if (!l_eyes.valid)
        return M64ERR_NOT_INIT;         /* no picture copied yet */

    source = l_eyes.source[eye];
    rect = &l_eyes.rect[eye];
    info->size = sizeof(m64p_agent_eye_info);
    info->width = rect->width;
    info->height = rect->height;
    info->layer = l_eyes.layer;
    info->picture = l_eyes.picture;
    if (pixels == NULL)
        return M64ERR_SUCCESS;

    row = (size_t) rect->width * 4;
    if (size < row * (size_t) rect->height)
        return M64ERR_INPUT_INVALID;
    whole_size = (size_t) l_eyes.width[source] * l_eyes.height[source] * 4;
    whole = (unsigned char *) malloc(whole_size);
    if (whole == NULL)
        return M64ERR_NO_MEMORY;
    ok = vr_gl_read_rgba(l_eyes.copy[source], whole);
    if (ok) {
        /* the submitted area, rows bottom-up like the image */
        out = (unsigned char *) pixels;
        for (y = 0; y < rect->height; ++y) {
            memcpy(out + (size_t) y * row,
                   whole + ((size_t) (rect->y + y) * l_eyes.width[source] + (size_t) rect->x) * 4, row);
        }
    }
    free(whole);
    return ok ? M64ERR_SUCCESS : M64ERR_SYSTEM_FAIL;
}

EXPORT m64p_error CALL Agent_ReadEyeScaled(int eye, int max_width, void *pixels, size_t size,
                                           m64p_agent_eye_info *info)
{
    const m64p_vr_rect *rect;
    unsigned int width, height;
    int source;

    if (eye < 0 || eye > 1 || info == NULL || info->size < sizeof(m64p_agent_eye_info))
        return M64ERR_INPUT_ASSERT;
    if (!agent_in_tick())
        return M64ERR_INVALID_STATE;
    if (!l_eyes.valid)
        return M64ERR_NOT_INIT;
    rect = &l_eyes.rect[eye];
    if (max_width <= 0 || max_width >= rect->width || rect->height <= 0)
        return Agent_ReadEye(eye, pixels, size, info);

    source = l_eyes.source[eye];
    width = (unsigned int) max_width;
    height = (unsigned int) (((uint64_t) rect->height * width + (unsigned int) rect->width / 2) / (unsigned int) rect->width);
    if (height == 0)
        height = 1;
    info->size = sizeof(m64p_agent_eye_info);
    info->width = (int) width;
    info->height = (int) height;
    info->layer = l_eyes.layer;
    info->picture = l_eyes.picture;
    if (pixels == NULL)
        return M64ERR_SUCCESS;
    if (size < (size_t) width * height * 4)
        return M64ERR_INPUT_INVALID;
    return vr_gl_read_rgba_scaled(l_eyes.copy[source], l_eyes.width[source], l_eyes.height[source],
                                  rect->x, rect->y, rect->width, rect->height, width, height, pixels)
        ? M64ERR_SUCCESS : M64ERR_SYSTEM_FAIL;
}
