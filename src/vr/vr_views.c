/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_views.c                                      *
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

/* Home pose, recentering and tracking modes.
 *
 * The home pose is the head centre (midpoint of the eyes) and its yaw, in the
 * LOCAL reference space. Rig views are the eye views relative to home: this is
 * the space the video plugin renders in, +X right, +Y up, -Z forward, metres.
 * The views handed back for submission are in LOCAL space. */

#include <math.h>
#include <string.h>

#include "api/callbacks.h"

#include "vr_internal.h"

static XrQuaternionf q_mul(XrQuaternionf a, XrQuaternionf b)
{
    XrQuaternionf r;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return r;
}

static XrQuaternionf q_conj(XrQuaternionf q)
{
    XrQuaternionf r = { -q.x, -q.y, -q.z, q.w };
    return r;
}

static XrQuaternionf q_normalize(XrQuaternionf q)
{
    const float n = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (n > 1e-6f) {
        q.x /= n; q.y /= n; q.z /= n; q.w /= n;
    } else {
        q.x = q.y = q.z = 0.0f; q.w = 1.0f;
    }
    return q;
}

static XrVector3f v_sub(XrVector3f a, XrVector3f b)
{
    XrVector3f r = { a.x - b.x, a.y - b.y, a.z - b.z };
    return r;
}

static XrVector3f v_add(XrVector3f a, XrVector3f b)
{
    XrVector3f r = { a.x + b.x, a.y + b.y, a.z + b.z };
    return r;
}

/* v' = q v q* */
static XrVector3f q_rotate(XrQuaternionf q, XrVector3f v)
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

/* Rotation about +Y; a positive yaw turns -Z (forward) towards -X (left). */
static XrQuaternionf q_from_yaw(float yaw)
{
    XrQuaternionf q = { 0.0f, sinf(yaw * 0.5f), 0.0f, cosf(yaw * 0.5f) };
    return q;
}

static float yaw_of(XrQuaternionf q)
{
    const XrVector3f forward = { 0.0f, 0.0f, -1.0f };
    const XrVector3f f = q_rotate(q, forward);
    if (fabsf(f.x) < 1e-6f && fabsf(f.z) < 1e-6f)
        return 0.0f; /* looking straight up or down */
    return atan2f(-f.x, -f.z);
}

static m64p_vr_pose to_m64p_pose(XrPosef p)
{
    m64p_vr_pose r;
    r.qx = p.orientation.x; r.qy = p.orientation.y; r.qz = p.orientation.z; r.qw = p.orientation.w;
    r.px = p.position.x; r.py = p.position.y; r.pz = p.position.z;
    return r;
}

static m64p_vr_fov to_m64p_fov(XrFovf f)
{
    m64p_vr_fov r;
    r.left = f.angleLeft; r.right = f.angleRight; r.up = f.angleUp; r.down = f.angleDown;
    return r;
}

void vr_views_reset(void)
{
    g_vr.home_valid = 0;
    g_vr.home.orientation.x = g_vr.home.orientation.y = g_vr.home.orientation.z = 0.0f;
    g_vr.home.orientation.w = 1.0f;
    g_vr.home.position.x = g_vr.home.position.y = g_vr.home.position.z = 0.0f;
    g_vr.head_valid = 0;
    memset(&g_vr.frame, 0, sizeof(g_vr.frame));
    g_vr.frame.size = sizeof(g_vr.frame);
}

XrPosef vr_screen_pose(void)
{
    const XrVector3f ahead = { 0.0f, 0.0f, -g_vr.cfg.screen_distance };
    XrPosef pose;
    pose.orientation = g_vr.home.orientation;
    pose.position = v_add(g_vr.home.position, q_rotate(g_vr.home.orientation, ahead));
    return pose;
}

/* An agent's head (vr_agent.c) in place of the tracked one, posed from home:
 * the eyes keep their offsets and rotations from the tracked head. */
static int vr_views_agent(const XrView tracked[2], int position_valid, XrVector3f *centre, XrQuaternionf *head,
                          XrView posed[2])
{
    float angles[3], offset[3];
    XrQuaternionf turn, posed_head, tracked_inv;
    XrVector3f from_home, posed_centre;
    int eye;

    if (!vr_agent_head(angles, offset))
        return 0;
    turn = vr_agent_rotation(angles);
    posed_head = q_mul(g_vr.home.orientation, turn);
    from_home.x = offset[0]; from_home.y = offset[1]; from_home.z = offset[2];
    posed_centre = v_add(g_vr.home.position, q_rotate(g_vr.home.orientation, from_home));
    tracked_inv = q_conj(*head);

    for (eye = 0; eye < 2; ++eye) {
        XrVector3f eye_offset;
        XrQuaternionf eye_rotation;
        if (position_valid) {
            eye_offset = q_rotate(tracked_inv, v_sub(tracked[eye].pose.position, *centre));
        } else {
            eye_offset.x = eye == 0 ? -0.032f : 0.032f;
            eye_offset.y = eye_offset.z = 0.0f;
        }
        eye_rotation = q_normalize(q_mul(tracked_inv, tracked[eye].pose.orientation));
        posed[eye] = tracked[eye];
        posed[eye].pose.orientation = q_normalize(q_mul(posed_head, eye_rotation));
        posed[eye].pose.position = v_add(posed_centre, q_rotate(posed_head, eye_offset));
    }
    *centre = posed_centre;
    *head = q_normalize(posed_head);
    return 1;
}

void vr_views_update(const XrView tracked[2], XrViewStateFlags flags)
{
    m64p_vr_frame *frame = &g_vr.frame;
    const int orientation_valid = (flags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0;
    int position_valid = (flags & XR_VIEW_STATE_POSITION_VALID_BIT) != 0;
    const XrView *views = tracked;
    XrView posed[2];
    XrVector3f centre;
    XrQuaternionf head, home_inv, head_inv;
    float dot;
    int eye;

    if (!orientation_valid) {
        /* Tracking lost: keep the last good views so nothing jumps. */
        frame->flags &= ~(M64VR_FRAME_ORIENTATION_VALID | M64VR_FRAME_POSITION_VALID);
        return;
    }

    /* Head centre and orientation: the midpoint of the eyes. Eyes may be canted. */
    if (position_valid) {
        centre.x = 0.5f * (views[0].pose.position.x + views[1].pose.position.x);
        centre.y = 0.5f * (views[0].pose.position.y + views[1].pose.position.y);
        centre.z = 0.5f * (views[0].pose.position.z + views[1].pose.position.z);
    } else {
        centre = g_vr.home.position;
    }
    dot = views[0].pose.orientation.x * views[1].pose.orientation.x + views[0].pose.orientation.y * views[1].pose.orientation.y
        + views[0].pose.orientation.z * views[1].pose.orientation.z + views[0].pose.orientation.w * views[1].pose.orientation.w;
    {
        const float s = dot < 0.0f ? -1.0f : 1.0f;
        XrQuaternionf mid;
        mid.x = views[0].pose.orientation.x + s * views[1].pose.orientation.x;
        mid.y = views[0].pose.orientation.y + s * views[1].pose.orientation.y;
        mid.z = views[0].pose.orientation.z + s * views[1].pose.orientation.z;
        mid.w = views[0].pose.orientation.w + s * views[1].pose.orientation.w;
        head = q_normalize(mid);
    }

    if (g_vr.recenter_requested || !g_vr.home_valid) {
        const int recenter = g_vr.recenter_requested || g_vr.cfg.recenter_on_start;
        if (recenter) {
            g_vr.home.orientation = q_from_yaw(yaw_of(head));
            g_vr.home.position = centre;
        } else {
            g_vr.home.orientation.x = g_vr.home.orientation.y = g_vr.home.orientation.z = 0.0f;
            g_vr.home.orientation.w = 1.0f;
            g_vr.home.position.x = g_vr.home.position.y = g_vr.home.position.z = 0.0f;
        }
        if (g_vr.recenter_requested)
            g_vr.recenters++;
        g_vr.home_valid = 1;
        g_vr.recenter_requested = 0;
        DebugMessage(M64MSG_INFO, "VR: home set to (%.3f, %.3f, %.3f) m, yaw %.1f deg",
                     g_vr.home.position.x, g_vr.home.position.y, g_vr.home.position.z,
                     yaw_of(g_vr.home.orientation) * 57.29578f);
    }

    /* Home follows the tracked head only: an agent's head is posed from it */
    if (vr_views_agent(tracked, position_valid, &centre, &head, posed)) {
        views = posed;
        position_valid = 1;
    }
    g_vr.head.orientation = head;
    g_vr.head.position = centre;
    g_vr.head_valid = 1;

    home_inv = q_conj(g_vr.home.orientation);
    head_inv = q_conj(head);

    for (eye = 0; eye < 2; ++eye) {
        const XrPosef *located = &views[eye].pose;
        XrPosef rig, submit;

        switch (g_vr.cfg.tracking_mode) {
        case VR_TRACKING_3DOF:
            /* Rotation from home; the eyes keep their offset from the head centre. */
            rig.orientation = q_mul(home_inv, located->orientation);
            rig.position = q_rotate(home_inv, v_sub(located->position, centre));
            submit.orientation = located->orientation;
            submit.position = v_add(g_vr.home.position, q_rotate(g_vr.home.orientation, rig.position));
            break;
        case VR_TRACKING_NONE:
            /* Render as if looking straight ahead from home; submitted with the real
             * head pose, so the picture stays in front of the face. */
            rig.orientation = q_mul(head_inv, located->orientation);
            rig.position = q_rotate(head_inv, v_sub(located->position, centre));
            submit = *located;
            break;
        case VR_TRACKING_6DOF:
        default:
            rig.orientation = q_mul(home_inv, located->orientation);
            rig.position = q_rotate(home_inv, v_sub(located->position, g_vr.home.position));
            submit = *located;
            break;
        }

        frame->rig[eye].pose = to_m64p_pose(rig);
        frame->rig[eye].fov = to_m64p_fov(views[eye].fov);
        frame->view[eye].pose = to_m64p_pose(submit);
        frame->view[eye].fov = to_m64p_fov(views[eye].fov);
    }

    frame->flags = M64VR_FRAME_ORIENTATION_VALID | M64VR_FRAME_HOME_VALID
                 | (position_valid ? M64VR_FRAME_POSITION_VALID : 0u);
    frame->camera_offset[0] = 0.0f;
    frame->camera_offset[1] = g_vr.cfg.camera_height;
    frame->camera_offset[2] = -g_vr.cfg.camera_forward;
    frame->units_per_meter = g_vr.cfg.units_per_meter;
    frame->screen_distance = g_vr.cfg.screen_distance;
    frame->screen_height = g_vr.cfg.screen_height;
}
