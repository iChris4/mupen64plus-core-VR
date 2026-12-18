/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_sim.c                                        *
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

/* A simulated headset, for testing without one. The video plugin sees a
 * running session: synthetic views, plain GL textures as eye images, and
 * submissions that are counted and, on request, written to BMP files. No
 * OpenXR runtime is involved.
 *
 * Environment variables ([VR] Enabled must still be true):
 *   M64P_VR_SIMULATE=1              use the simulated headset
 *   M64P_VR_SIM_HEAD=y,p,r,x,y,z    head pose relative to home: yaw, pitch and
 *                                   roll in degrees, position in metres
 *   M64P_VR_SIM_SIZE=WxH            eye image size (default 1248x1344)
 *   M64P_VR_SIM_DUMP=dir            write eye images to this directory
 *   M64P_VR_SIM_DUMP_AT=n1,n2,...   ... for these pictures (submit count)
 *   M64P_VR_SIM_QUIT=1              stop emulation after the last dump
 *   M64P_VR_SIM_HZ=n                display rate of the simulated runtime (90)
 *   M64P_VR_SIM_THROTTLE=n          it takes a frame every n display periods
 *                                   (1; SteamVR throttles to 2 when an app is
 *                                   late)
 *   M64P_VR_SIM_PAD=from-to:input[=value],...
 *                                   VR controller inputs held from picture
 *                                   from to picture to: a, b, x, y, menu
 *                                   (buttons), ls (the left stick's click:
 *                                   the VR menu), rs (the right stick's),
 *                                   lx, ly, rx, ry (sticks), lt, rt (triggers),
 *                                   lg, rg (grips); value defaults to 1 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api/callbacks.h"
#include "main/main.h"

#include "vr_internal.h"

#define VR_SIM_IMAGES 3
#define VR_SIM_MAX_DUMPS 32
#define VR_SIM_MAX_PAD 16
#define VR_GL_RGBA8 0x8058

static struct {
    uint32_t texture[2][VR_SIM_IMAGES];
    uint32_t next[2];
    float head[6];
    char dump_dir[260];
    unsigned int dump_at[VR_SIM_MAX_DUMPS];
    unsigned int dump_count;
    unsigned int dumps_done;
    int quit;
    uint64_t submits;
    int64_t period_ns;
    int throttle;
    int64_t slot_ns;            /* when the last frame was given */
    struct {
        unsigned int from, to;
        char input[8];
        float value;
    } pad[VR_SIM_MAX_PAD];
    unsigned int pad_count;
} l_sim;

static int env_true(const char *name)
{
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0' && strcmp(value, "0") != 0;
}

int vr_sim_requested(void)
{
    return env_true("M64P_VR_SIMULATE");
}

static XrQuaternionf quat_axis(float x, float y, float z, float angle)
{
    XrQuaternionf q;
    const float s = sinf(angle * 0.5f);
    q.x = x * s; q.y = y * s; q.z = z * s; q.w = cosf(angle * 0.5f);
    return q;
}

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

/* Eye views of a head posed by M64P_VR_SIM_HEAD, with a Quest 3 like field of view. */
static void vr_sim_locate(void)
{
    const float deg = 0.017453293f;
    XrView views[2];
    XrQuaternionf head;
    int eye;

    head = quat_mul(quat_axis(0.0f, 1.0f, 0.0f, l_sim.head[0] * deg),
           quat_mul(quat_axis(1.0f, 0.0f, 0.0f, l_sim.head[1] * deg),
                    quat_axis(0.0f, 0.0f, 1.0f, l_sim.head[2] * deg)));

    memset(views, 0, sizeof(views));
    for (eye = 0; eye < 2; ++eye) {
        const XrVector3f offset = { eye == 0 ? -0.032f : 0.032f, 0.0f, 0.0f };
        const XrVector3f rotated = quat_rotate(head, offset);
        views[eye].type = XR_TYPE_VIEW;
        views[eye].pose.orientation = head;
        views[eye].pose.position.x = l_sim.head[3] + rotated.x;
        views[eye].pose.position.y = l_sim.head[4] + rotated.y;
        views[eye].pose.position.z = l_sim.head[5] + rotated.z;
        /* the nose side is the narrower one */
        views[eye].fov.angleLeft = (eye == 0 ? -52.0f : -44.0f) * deg;
        views[eye].fov.angleRight = (eye == 0 ? 44.0f : 52.0f) * deg;
        views[eye].fov.angleUp = 45.0f * deg;
        views[eye].fov.angleDown = -50.0f * deg;
    }

    vr_views_update(views, XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT);
    g_vr.frame.frame_id++;
    vr_agent_views_located();
    g_vr.frame.display_period = 11111111;
    g_vr.frame.display_time = vr_host_time_ns();
}

static void vr_sim_parse_pad(const char *list)
{
    while (list != NULL && *list != '\0' && l_sim.pad_count < VR_SIM_MAX_PAD) {
        unsigned int from, to;
        char input[8];
        float value = 1.0f;
        int used = 0;

        if (sscanf(list, "%u-%u:%7[a-z]%n", &from, &to, input, &used) < 3 || used == 0)
            break;
        list += used;
        if (*list == '=') {
            char *end;
            value = strtof(list + 1, &end);
            list = end;
        }
        l_sim.pad[l_sim.pad_count].from = from;
        l_sim.pad[l_sim.pad_count].to = to;
        strcpy(l_sim.pad[l_sim.pad_count].input, input);
        l_sim.pad[l_sim.pad_count].value = value;
        l_sim.pad_count++;
        list = strchr(list, ',');
        if (list != NULL)
            list++;
    }
}

void vr_sim_hands(struct vr_hands *hands)
{
    unsigned int i;

    memset(hands, 0, sizeof(*hands));
    for (i = 0; i < l_sim.pad_count; ++i) {
        const char *input = l_sim.pad[i].input;
        const float value = l_sim.pad[i].value;

        if (l_sim.submits < l_sim.pad[i].from || l_sim.submits > l_sim.pad[i].to)
            continue;
        if (strcmp(input, "a") == 0) hands->buttons |= VR_HAND_A;
        else if (strcmp(input, "b") == 0) hands->buttons |= VR_HAND_B;
        else if (strcmp(input, "menu") == 0) hands->buttons |= VR_HAND_MENU;
        else if (strcmp(input, "ls") == 0) hands->buttons |= VR_HAND_LEFT_STICK;
        else if (strcmp(input, "x") == 0) hands->buttons |= VR_HAND_X;
        else if (strcmp(input, "y") == 0) hands->buttons |= VR_HAND_Y;
        else if (strcmp(input, "rs") == 0) hands->buttons |= VR_HAND_RIGHT_STICK;
        else if (strcmp(input, "lx") == 0) hands->stick[0][0] = value;
        else if (strcmp(input, "ly") == 0) hands->stick[0][1] = value;
        else if (strcmp(input, "rx") == 0) hands->stick[1][0] = value;
        else if (strcmp(input, "ry") == 0) hands->stick[1][1] = value;
        else if (strcmp(input, "lt") == 0) hands->trigger[0] = value;
        else if (strcmp(input, "rt") == 0) hands->trigger[1] = value;
        else if (strcmp(input, "lg") == 0) hands->grip[0] = value;
        else if (strcmp(input, "rg") == 0) hands->grip[1] = value;
    }
}

m64p_error vr_sim_init(m64p_vr_swapchain_info *info)
{
    const char *value;
    unsigned int width = 1248, height = 1344;
    int eye;

    memset(&l_sim, 0, sizeof(l_sim));

    value = getenv("M64P_VR_SIM_SIZE");
    if (value != NULL && sscanf(value, "%ux%u", &width, &height) != 2) {
        width = 1248;
        height = 1344;
    }
    if (width < 64) width = 64;
    if (height < 64) height = 64;

    value = getenv("M64P_VR_SIM_HEAD");
    if (value != NULL)
        sscanf(value, "%f,%f,%f,%f,%f,%f", &l_sim.head[0], &l_sim.head[1], &l_sim.head[2],
               &l_sim.head[3], &l_sim.head[4], &l_sim.head[5]);

    value = getenv("M64P_VR_SIM_DUMP");
    if (value != NULL && value[0] != '\0') {
        const char *list = getenv("M64P_VR_SIM_DUMP_AT");
        strncpy(l_sim.dump_dir, value, sizeof(l_sim.dump_dir) - 1);
        while (list != NULL && *list != '\0' && l_sim.dump_count < VR_SIM_MAX_DUMPS) {
            char *end;
            const unsigned long n = strtoul(list, &end, 10);
            if (end == list)
                break;
            l_sim.dump_at[l_sim.dump_count++] = (unsigned int) n;
            list = (*end == ',') ? end + 1 : end;
        }
    }
    l_sim.quit = env_true("M64P_VR_SIM_QUIT");
    value = getenv("M64P_VR_SIM_HZ");
    l_sim.period_ns = 1000000000LL / (value != NULL && atoi(value) >= 30 && atoi(value) <= 240 ? atoi(value) : 90);
    value = getenv("M64P_VR_SIM_THROTTLE");
    l_sim.throttle = value != NULL && atoi(value) >= 1 && atoi(value) <= 4 ? atoi(value) : 1;
    vr_sim_parse_pad(getenv("M64P_VR_SIM_PAD"));

    for (eye = 0; eye < 2; ++eye) {
        if (!vr_gl_sim_create_textures(l_sim.texture[eye], VR_SIM_IMAGES, width, height)) {
            DebugMessage(M64MSG_ERROR, "VR: simulated headset: cannot create the eye images");
            vr_gl_sim_delete_textures(l_sim.texture[0], VR_SIM_IMAGES);
            return M64ERR_SYSTEM_FAIL;
        }
    }

    g_vr.sim = 1;
    g_vr.sc_width = width;
    g_vr.sc_height = height;
    g_vr.sc_format = VR_GL_RGBA8;
    g_vr.sc_srgb = 0;

    vr_views_reset();
    /* Home is the origin, so M64P_VR_SIM_HEAD is the head's offset from it. */
    g_vr.home_valid = 1;
    vr_sim_locate();

    info->width = width;
    info->height = height;
    info->format = VR_GL_RGBA8;
    info->is_srgb = 0;

    DebugMessage(M64MSG_INFO, "VR: simulated headset, eye images %ux%u, head (%.0f, %.0f, %.0f) deg (%.3f, %.3f, %.3f) m, "
                 "%.0f Hz, a frame every %d periods%s; %u scripted controller inputs",
                 width, height, l_sim.head[0], l_sim.head[1], l_sim.head[2], l_sim.head[3], l_sim.head[4], l_sim.head[5],
                 1e9 / (double) l_sim.period_ns, l_sim.throttle, l_sim.dump_count > 0 ? ", dumping pictures" : "",
                 l_sim.pad_count);
    return M64ERR_SUCCESS;
}

void vr_sim_shutdown(void)
{
    vr_gl_sim_delete_textures(l_sim.texture[0], VR_SIM_IMAGES);
    vr_gl_sim_delete_textures(l_sim.texture[1], VR_SIM_IMAGES);
    DebugMessage(M64MSG_INFO, "VR: simulated session closed after %llu frames (%llu repeated without a new picture)",
                 (unsigned long long) g_vr.frames_ended, (unsigned long long) g_vr.frames_repeated);
    g_vr.sim = 0;
}

/* xrWaitFrame and xrBeginFrame of a runtime giving a frame every throttle
 * display periods: blocks until the next one, or returns at once when the
 * caller is late. */
int vr_sim_wait_begin(void)
{
    const int64_t period = l_sim.period_ns * l_sim.throttle;
    int64_t now = vr_host_time_ns();

    if (l_sim.slot_ns == 0 || now - l_sim.slot_ns > 8 * period) {
        l_sim.slot_ns = now;
    } else {
        l_sim.slot_ns += period;
        while (l_sim.slot_ns + period <= now)
            l_sim.slot_ns += period;
    }
    while ((now = vr_host_time_ns()) < l_sim.slot_ns) {
        const int64_t left = l_sim.slot_ns - now;
        vr_sleep_ms(left >= 2000000 ? (unsigned int) (left / 1000000) - 1 : 0);
    }

    g_vr.last_wait_host_ns = now;
    g_vr.frame_state.predictedDisplayPeriod = l_sim.period_ns;
    g_vr.frame_state.predictedDisplayTime = l_sim.slot_ns + 2 * l_sim.period_ns;
    g_vr.frame_state.shouldRender = XR_TRUE;
    g_vr.frame_begun = 1;
    vr_sim_locate();
    return 1;
}

void vr_sim_end_frame(void)
{
    g_vr.frame_begun = 0;
    g_vr.frames_ended++;
}

m64p_error vr_sim_acquire(int eye, uint64_t *image)
{
    if (!g_vr.acquired[eye]) {
        g_vr.acquired_index[eye] = l_sim.next[eye];
        l_sim.next[eye] = (l_sim.next[eye] + 1) % VR_SIM_IMAGES;
        g_vr.acquired[eye] = 1;
    }
    *image = l_sim.texture[eye][g_vr.acquired_index[eye]];
    return M64ERR_SUCCESS;
}

m64p_error vr_sim_release(int eye)
{
    if (!g_vr.acquired[eye])
        return M64ERR_INVALID_STATE;
    vr_agent_released(eye, l_sim.texture[eye][g_vr.acquired_index[eye]]);
    g_vr.acquired[eye] = 0;
    g_vr.released_once[eye] = 1;
    return M64ERR_SUCCESS;
}

static const char *layer_name(m64p_vr_layer layer)
{
    switch (layer) {
    case M64VR_LAYER_PROJECTION: return "projection";
    case M64VR_LAYER_QUAD_MONO: return "quad-mono";
    case M64VR_LAYER_QUAD_STEREO: return "quad-stereo";
    default: return "none";
    }
}

static void vr_sim_dump(const m64p_vr_submit *submit)
{
    unsigned int i;
    int eye;
    int due = 0;

    for (i = 0; i < l_sim.dump_count; ++i) {
        if (l_sim.dump_at[i] == (unsigned int) l_sim.submits)
            due = 1;
    }
    if (!due)
        return;

    for (eye = 0; eye < 2; ++eye) {
        /* The last image released for this eye: the one just drawn. */
        const uint32_t index = (l_sim.next[eye] + VR_SIM_IMAGES - 1) % VR_SIM_IMAGES;
        char path[400];
        snprintf(path, sizeof(path), "%s/p%05u_%s_%c.bmp", l_sim.dump_dir, (unsigned int) l_sim.submits,
                 layer_name(submit->layer), eye == 0 ? 'L' : 'R');
        if (!vr_gl_sim_write_bmp(l_sim.texture[eye][index], g_vr.sc_width, g_vr.sc_height, path))
            DebugMessage(M64MSG_WARNING, "VR: cannot write %s", path);
    }
    DebugMessage(M64MSG_INFO, "VR: simulated headset: picture %u (%s) written",
                 (unsigned int) l_sim.submits, layer_name(submit->layer));

    if (++l_sim.dumps_done >= l_sim.dump_count && l_sim.quit)
        main_stop();
}

m64p_error vr_sim_submit(const m64p_vr_submit *submit)
{
    l_sim.submits++;
    if (l_sim.dump_count > 0 && l_sim.dumps_done < l_sim.dump_count)
        vr_sim_dump(submit);
    return M64ERR_SUCCESS;
}
