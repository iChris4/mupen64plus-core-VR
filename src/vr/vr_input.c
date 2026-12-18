/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_input.c                                      *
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

/* The VR controllers as an N64 controller. They are read through OpenXR
 * actions when the game polls controller [VR] ControllerPort, and added to
 * what the input plugin reports for it, so a gamepad keeps working beside
 * them. [VR] Map* binds each N64 input to a VR input (vr_config.c); by
 * default:
 *
 *   left stick      analog stick
 *   right stick     C buttons; the D-pad while the right grip is held
 *   A, B            A, B
 *   left trigger    Z
 *   left grip       L
 *   right trigger   R
 *   menu (left)     Start
 *
 * Start's input starts when tapped and recentres the view when held. A
 * binding held with a modifier (RightGrip+RightStickUp) keeps the same input
 * alone from playing its own binding meanwhile. [VR] LeftHanded mirrors the
 * hands first: the bindings stay named for a right-handed player.
 *
 * The game's rumble pak vibrates both controllers. The action set lives as
 * long as the instance (bindings can only be suggested before the first
 * attach) and is attached to each session. Everything runs on the emulation
 * thread.
 *
 * The frontend's VR menu (vr_menu.c) reads them too, with each hand's aim
 * pose (its laser) and the left thumbstick's click (which opens it), once per
 * headset frame. While the menu is open, the game gets nothing from them. */

#include <math.h>
#include <string.h>

#include "api/callbacks.h"
#include "api/m64p_plugin.h"

#include "vr.h"
#include "vr_internal.h"

#define VR_STICK_DEADZONE 0.15
#define VR_PRESS 0.5f                   /* an analog input counts as a button above this ... */
#define VR_RELEASE 0.35f                /* ... until it drops below this */
#define VR_START_HOLD_NS 600000000LL    /* Start's input held this long recentres */
#define VR_START_PULSE_NS 100000000LL   /* a tap of it holds Start this long */
#define VR_UPDATE_NS 1000000LL          /* polls closer together share one reading */
#define VR_RUMBLE_NS 250000000LL        /* each vibration, renewed while the rumble pak runs */
#define VR_RUMBLE_RENEW_NS 100000000LL
/* RMG-Input's stick: 85 along the axes, 69 on the diagonals (an octagonal gate) */
#define VR_AXIS_PEAK 85.0
#define VR_DIAGONAL 69.0
/* the 14 N64 buttons of BUTTONS; the two bits above are the plugin's pak switches */
#define VR_BUTTON_MASK 0x3fffu

#define VR_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

enum vr_action_id {
    VR_ACT_LEFT_STICK,
    VR_ACT_RIGHT_STICK,
    VR_ACT_LEFT_TRIGGER,
    VR_ACT_RIGHT_TRIGGER,
    VR_ACT_LEFT_GRIP,
    VR_ACT_RIGHT_GRIP,
    VR_ACT_A,
    VR_ACT_B,
    VR_ACT_MENU,
    VR_ACT_RUMBLE,
    VR_ACT_AIM,
    VR_ACT_MENU_TOGGLE,
    VR_ACT_X,
    VR_ACT_Y,
    VR_ACT_RIGHT_STICK_CLICK,
    VR_ACT_COUNT
};

/* Names the runtime shows in its binding editor (SteamVR): the inputs, as
 * [VR] Map* gives them their N64 roles. */
static const struct {
    const char *name;
    const char *localized;
    XrActionType type;
} l_actions[VR_ACT_COUNT] = {
    { "left_stick", "Left stick", XR_ACTION_TYPE_VECTOR2F_INPUT },
    { "right_stick", "Right stick", XR_ACTION_TYPE_VECTOR2F_INPUT },
    { "left_trigger", "Left trigger", XR_ACTION_TYPE_FLOAT_INPUT },
    { "right_trigger", "Right trigger", XR_ACTION_TYPE_FLOAT_INPUT },
    { "left_grip", "Left grip", XR_ACTION_TYPE_FLOAT_INPUT },
    { "right_grip", "Right grip", XR_ACTION_TYPE_FLOAT_INPUT },
    { "a", "A (right)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "b", "B (right)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "menu", "Menu (left)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "rumble", "Rumble pak", XR_ACTION_TYPE_VIBRATION_OUTPUT },
    { "aim", "VR menu pointer", XR_ACTION_TYPE_POSE_INPUT },
    { "menu_toggle", "VR menu (open, close)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "x", "X (left)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "y", "Y (left)", XR_ACTION_TYPE_BOOLEAN_INPUT },
    { "right_stick_click", "Right stick click", XR_ACTION_TYPE_BOOLEAN_INPUT },
};

struct vr_binding {
    int action;
    const char *path;
};

static const struct vr_binding l_touch[] = {
    { VR_ACT_LEFT_STICK, "/user/hand/left/input/thumbstick" },
    { VR_ACT_RIGHT_STICK, "/user/hand/right/input/thumbstick" },
    { VR_ACT_LEFT_TRIGGER, "/user/hand/left/input/trigger/value" },
    { VR_ACT_RIGHT_TRIGGER, "/user/hand/right/input/trigger/value" },
    { VR_ACT_LEFT_GRIP, "/user/hand/left/input/squeeze/value" },
    { VR_ACT_RIGHT_GRIP, "/user/hand/right/input/squeeze/value" },
    { VR_ACT_A, "/user/hand/right/input/a/click" },
    { VR_ACT_B, "/user/hand/right/input/b/click" },
    { VR_ACT_MENU, "/user/hand/left/input/menu/click" },
    { VR_ACT_RUMBLE, "/user/hand/left/output/haptic" },
    { VR_ACT_RUMBLE, "/user/hand/right/output/haptic" },
    { VR_ACT_AIM, "/user/hand/left/input/aim/pose" },
    { VR_ACT_AIM, "/user/hand/right/input/aim/pose" },
    { VR_ACT_MENU_TOGGLE, "/user/hand/left/input/thumbstick/click" },
    { VR_ACT_X, "/user/hand/left/input/x/click" },
    { VR_ACT_Y, "/user/hand/left/input/y/click" },
    { VR_ACT_RIGHT_STICK_CLICK, "/user/hand/right/input/thumbstick/click" },
};

/* The Index has no menu button: the left B is the menu, the left A is X. */
static const struct vr_binding l_index[] = {
    { VR_ACT_LEFT_STICK, "/user/hand/left/input/thumbstick" },
    { VR_ACT_RIGHT_STICK, "/user/hand/right/input/thumbstick" },
    { VR_ACT_LEFT_TRIGGER, "/user/hand/left/input/trigger/value" },
    { VR_ACT_RIGHT_TRIGGER, "/user/hand/right/input/trigger/value" },
    { VR_ACT_LEFT_GRIP, "/user/hand/left/input/squeeze/value" },
    { VR_ACT_RIGHT_GRIP, "/user/hand/right/input/squeeze/value" },
    { VR_ACT_A, "/user/hand/right/input/a/click" },
    { VR_ACT_B, "/user/hand/right/input/b/click" },
    { VR_ACT_MENU, "/user/hand/left/input/b/click" },
    { VR_ACT_RUMBLE, "/user/hand/left/output/haptic" },
    { VR_ACT_RUMBLE, "/user/hand/right/output/haptic" },
    { VR_ACT_AIM, "/user/hand/left/input/aim/pose" },
    { VR_ACT_AIM, "/user/hand/right/input/aim/pose" },
    { VR_ACT_MENU_TOGGLE, "/user/hand/left/input/thumbstick/click" },
    { VR_ACT_X, "/user/hand/left/input/a/click" },
    { VR_ACT_RIGHT_STICK_CLICK, "/user/hand/right/input/thumbstick/click" },
};

/* Any controller: select is A on the right hand, B on the left. */
static const struct vr_binding l_simple[] = {
    { VR_ACT_A, "/user/hand/right/input/select/click" },
    { VR_ACT_B, "/user/hand/left/input/select/click" },
    { VR_ACT_MENU, "/user/hand/left/input/menu/click" },
    { VR_ACT_MENU, "/user/hand/right/input/menu/click" },
    { VR_ACT_RUMBLE, "/user/hand/left/output/haptic" },
    { VR_ACT_RUMBLE, "/user/hand/right/output/haptic" },
    { VR_ACT_AIM, "/user/hand/left/input/aim/pose" },
    { VR_ACT_AIM, "/user/hand/right/input/aim/pose" },
};

/* SteamVR adapts these to other controllers (PSVR2 Sense, Vive, WMR). */
static const struct {
    const char *profile;
    const struct vr_binding *bindings;
    unsigned int count;
} l_profiles[] = {
    { "/interaction_profiles/oculus/touch_controller", l_touch, VR_ARRAY_SIZE(l_touch) },
    { "/interaction_profiles/valve/index_controller", l_index, VR_ARRAY_SIZE(l_index) },
    { "/interaction_profiles/khr/simple_controller", l_simple, VR_ARRAY_SIZE(l_simple) },
};

#define VR_MAX_BINDINGS 24

static struct {
    /* per instance */
    XrActionSet set;
    XrAction action[VR_ACT_COUNT];
    XrPath hand_path[2];
    int failed;                 /* don't try again on this instance */

    /* per session */
    int active;                 /* the controllers can be read (attached, or simulated) */
    XrSpace aim_space[2];       /* each hand's aim pose */
    struct vr_hands hands;
    int readable;               /* the last reading had the controllers */
    int64_t last_update_ns;
    uint32_t held;              /* analog inputs read as pressed (1 << VR_SRC_*), with hysteresis */
    uint32_t n64;               /* the N64 controller, BUTTONS layout */
    int start_down;             /* Start's input */
    int start_hold_done;
    int64_t start_down_ns;
    int64_t start_until_ns;
    int rumbling;
    int64_t rumble_ns;          /* when the vibration was last renewed */
} l_in;

static XrPath vr_path(const char *string)
{
    XrPath path = XR_NULL_PATH;
    if (XR_FAILED(g_xr.StringToPath(g_vr.instance, string, &path)))
        return XR_NULL_PATH;
    return path;
}

static void vr_input_clear(void)
{
    memset(&l_in.hands, 0, sizeof(l_in.hands));
    l_in.readable = 0;
    l_in.last_update_ns = 0;
    l_in.held = 0;
    l_in.n64 = 0;
    l_in.start_down = 0;
    l_in.start_hold_done = 0;
    l_in.start_until_ns = 0;
    l_in.rumbling = 0;
}

/* --------------------------------------------------------------- actions */

static int vr_create_actions(void)
{
    XrActionSetCreateInfo set_info;
    XrActionSuggestedBinding suggested[VR_MAX_BINDINGS];
    unsigned int i, j, count;

    if (l_in.failed || !g_vr.have_actions)
        return 0;
    if (l_in.set != XR_NULL_HANDLE)
        return 1;
    l_in.failed = 1;    /* until everything below worked */

    memset(&set_info, 0, sizeof(set_info));
    set_info.type = XR_TYPE_ACTION_SET_CREATE_INFO;
    strcpy(set_info.actionSetName, "n64_controller");
    strcpy(set_info.localizedActionSetName, "N64 controller");
    if (!vr_xr_check(g_xr.CreateActionSet(g_vr.instance, &set_info, &l_in.set), "xrCreateActionSet")) {
        l_in.set = XR_NULL_HANDLE;
        return 0;
    }

    l_in.hand_path[0] = vr_path("/user/hand/left");
    l_in.hand_path[1] = vr_path("/user/hand/right");

    for (i = 0; i < VR_ACT_COUNT; ++i) {
        XrActionCreateInfo info;
        memset(&info, 0, sizeof(info));
        info.type = XR_TYPE_ACTION_CREATE_INFO;
        strcpy(info.actionName, l_actions[i].name);
        strcpy(info.localizedActionName, l_actions[i].localized);
        info.actionType = l_actions[i].type;
        /* per hand: each hand's aim, and a vibration of one hand */
        if ((i == VR_ACT_AIM || i == VR_ACT_RUMBLE) && l_in.hand_path[0] != XR_NULL_PATH
            && l_in.hand_path[1] != XR_NULL_PATH) {
            info.countSubactionPaths = 2;
            info.subactionPaths = l_in.hand_path;
        }
        if (!vr_xr_check(g_xr.CreateAction(l_in.set, &info, &l_in.action[i]), "xrCreateAction"))
            return 0;
    }

    for (i = 0; i < VR_ARRAY_SIZE(l_profiles); ++i) {
        XrInteractionProfileSuggestedBinding profile;
        XrResult result;

        count = 0;
        for (j = 0; j < l_profiles[i].count && count < VR_MAX_BINDINGS; ++j) {
            suggested[count].action = l_in.action[l_profiles[i].bindings[j].action];
            suggested[count].binding = vr_path(l_profiles[i].bindings[j].path);
            if (suggested[count].binding != XR_NULL_PATH)
                count++;
        }
        memset(&profile, 0, sizeof(profile));
        profile.type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
        profile.interactionProfile = vr_path(l_profiles[i].profile);
        profile.countSuggestedBindings = count;
        profile.suggestedBindings = suggested;
        result = g_xr.SuggestInteractionProfileBindings(g_vr.instance, &profile);
        if (XR_FAILED(result))
            DebugMessage(M64MSG_WARNING, "VR: the runtime refused the bindings for %s (XrResult %d)",
                         l_profiles[i].profile, (int) result);
    }

    l_in.failed = 0;
    return 1;
}

static int vr_get_bool(int action)
{
    XrActionStateGetInfo info;
    XrActionStateBoolean state;

    memset(&info, 0, sizeof(info));
    info.type = XR_TYPE_ACTION_STATE_GET_INFO;
    info.action = l_in.action[action];
    memset(&state, 0, sizeof(state));
    state.type = XR_TYPE_ACTION_STATE_BOOLEAN;
    if (XR_FAILED(g_xr.GetActionStateBoolean(g_vr.session, &info, &state)) || !state.isActive)
        return 0;
    return state.currentState != XR_FALSE;
}

static float vr_get_float(int action)
{
    XrActionStateGetInfo info;
    XrActionStateFloat state;

    memset(&info, 0, sizeof(info));
    info.type = XR_TYPE_ACTION_STATE_GET_INFO;
    info.action = l_in.action[action];
    memset(&state, 0, sizeof(state));
    state.type = XR_TYPE_ACTION_STATE_FLOAT;
    if (XR_FAILED(g_xr.GetActionStateFloat(g_vr.session, &info, &state)) || !state.isActive)
        return 0.0f;
    return state.currentState;
}

static void vr_get_vector(int action, float out[2])
{
    XrActionStateGetInfo info;
    XrActionStateVector2f state;

    out[0] = out[1] = 0.0f;
    memset(&info, 0, sizeof(info));
    info.type = XR_TYPE_ACTION_STATE_GET_INFO;
    info.action = l_in.action[action];
    memset(&state, 0, sizeof(state));
    state.type = XR_TYPE_ACTION_STATE_VECTOR2F;
    if (XR_FAILED(g_xr.GetActionStateVector2f(g_vr.session, &info, &state)) || !state.isActive)
        return;
    out[0] = state.currentState.x;
    out[1] = state.currentState.y;
}

/* Each hand's aim pose at the display time of the frame being ended. */
static void vr_locate_aims(struct vr_hands *hands)
{
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    const XrTime time = g_vr.frame_state.predictedDisplayTime;
    int hand;

    for (hand = 0; hand < 2; ++hand) {
        XrSpaceLocation location;

        hands->aim_valid[hand] = 0;
        if (l_in.aim_space[hand] == XR_NULL_HANDLE || time <= 0)
            continue;
        memset(&location, 0, sizeof(location));
        location.type = XR_TYPE_SPACE_LOCATION;
        if (XR_FAILED(g_xr.LocateSpace(l_in.aim_space[hand], g_vr.local_space, time, &location))
            || (location.locationFlags & valid) != valid)
            continue;
        hands->aim[hand] = location.pose;
        hands->aim_valid[hand] = 1;
    }
}

/* Returns 0 when the controllers can't be read (the session is not focused:
 * headset off, system menu open). */
static int vr_read_actions(struct vr_hands *hands)
{
    XrActiveActionSet active;
    XrActionsSyncInfo sync;

    memset(hands, 0, sizeof(*hands));
    if (!g_vr.session_running || g_vr.session_state != XR_SESSION_STATE_FOCUSED)
        return 0;

    active.actionSet = l_in.set;
    active.subactionPath = XR_NULL_PATH;
    memset(&sync, 0, sizeof(sync));
    sync.type = XR_TYPE_ACTIONS_SYNC_INFO;
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    if (g_xr.SyncActions(g_vr.session, &sync) != XR_SUCCESS)
        return 0;

    vr_get_vector(VR_ACT_LEFT_STICK, hands->stick[0]);
    vr_get_vector(VR_ACT_RIGHT_STICK, hands->stick[1]);
    hands->trigger[0] = vr_get_float(VR_ACT_LEFT_TRIGGER);
    hands->trigger[1] = vr_get_float(VR_ACT_RIGHT_TRIGGER);
    hands->grip[0] = vr_get_float(VR_ACT_LEFT_GRIP);
    hands->grip[1] = vr_get_float(VR_ACT_RIGHT_GRIP);
    if (vr_get_bool(VR_ACT_A))
        hands->buttons |= VR_HAND_A;
    if (vr_get_bool(VR_ACT_B))
        hands->buttons |= VR_HAND_B;
    if (vr_get_bool(VR_ACT_MENU))
        hands->buttons |= VR_HAND_MENU;
    if (vr_get_bool(VR_ACT_MENU_TOGGLE))
        hands->buttons |= VR_HAND_LEFT_STICK;
    if (vr_get_bool(VR_ACT_X))
        hands->buttons |= VR_HAND_X;
    if (vr_get_bool(VR_ACT_Y))
        hands->buttons |= VR_HAND_Y;
    if (vr_get_bool(VR_ACT_RIGHT_STICK_CLICK))
        hands->buttons |= VR_HAND_RIGHT_STICK;
    vr_locate_aims(hands);
    return 1;
}

/* Both hands (hand -1), or one. */
static void vr_haptic_hand(int hand, float amplitude, int64_t duration_ns)
{
    XrHapticActionInfo info;
    XrHapticVibration vibration;

    if (g_vr.sim || !l_in.active)
        return;
    memset(&info, 0, sizeof(info));
    info.type = XR_TYPE_HAPTIC_ACTION_INFO;
    info.action = l_in.action[VR_ACT_RUMBLE];
    if (hand == 0 || hand == 1)
        info.subactionPath = l_in.hand_path[hand];
    memset(&vibration, 0, sizeof(vibration));
    vibration.type = XR_TYPE_HAPTIC_VIBRATION;
    vibration.duration = duration_ns;
    vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
    vibration.amplitude = amplitude;
    g_xr.ApplyHapticFeedback(g_vr.session, &info, (const XrHapticBaseHeader *) &vibration);
}

static void vr_haptic(float amplitude, int64_t duration_ns)
{
    vr_haptic_hand(-1, amplitude, duration_ns);
}

static void vr_haptic_stop(void)
{
    XrHapticActionInfo info;

    if (g_vr.sim || !l_in.active)
        return;
    memset(&info, 0, sizeof(info));
    info.type = XR_TYPE_HAPTIC_ACTION_INFO;
    info.action = l_in.action[VR_ACT_RUMBLE];
    g_xr.StopHapticFeedback(g_vr.session, &info);
}

/* --------------------------------------------------------------- mapping */

/* An analog input as a button: pressed above VR_PRESS, until it drops below
 * VR_RELEASE. */
static int vr_press(int source, float value)
{
    const uint32_t bit = 1u << source;
    const int pressed = value > ((l_in.held & bit) ? VR_RELEASE : VR_PRESS);
    if (pressed)
        l_in.held |= bit;
    else
        l_in.held &= ~bit;
    return pressed;
}

/* The hands as a left-handed player's: each plays the other's role. The
 * menu button stays (only the left hand has one). */
static void vr_mirror_hands(struct vr_hands *hands)
{
    static const unsigned int pairs[][2] = {
        { VR_HAND_A, VR_HAND_X }, { VR_HAND_B, VR_HAND_Y }, { VR_HAND_LEFT_STICK, VR_HAND_RIGHT_STICK },
    };
    unsigned int buttons = hands->buttons & VR_HAND_MENU;
    unsigned int i;
    float t;

    for (i = 0; i < 2; ++i) {
        t = hands->stick[0][i]; hands->stick[0][i] = hands->stick[1][i]; hands->stick[1][i] = t;
    }
    t = hands->trigger[0]; hands->trigger[0] = hands->trigger[1]; hands->trigger[1] = t;
    t = hands->grip[0]; hands->grip[0] = hands->grip[1]; hands->grip[1] = t;
    for (i = 0; i < VR_ARRAY_SIZE(pairs); ++i) {
        if (hands->buttons & pairs[i][0]) buttons |= pairs[i][1];
        if (hands->buttons & pairs[i][1]) buttons |= pairs[i][0];
    }
    hands->buttons = buttons;
}

/* Which VR inputs are pressed (1 << VR_SRC_*); the whole sticks never are. */
static uint32_t vr_sources(const struct vr_hands *hands)
{
    static const struct { int source; unsigned int button; } buttons[] = {
        { VR_SRC_A, VR_HAND_A }, { VR_SRC_B, VR_HAND_B }, { VR_SRC_X, VR_HAND_X }, { VR_SRC_Y, VR_HAND_Y },
        { VR_SRC_MENU, VR_HAND_MENU }, { VR_SRC_RIGHT_STICK_CLICK, VR_HAND_RIGHT_STICK },
    };
    uint32_t pressed = 0;
    unsigned int i;
    int hand;

    for (i = 0; i < VR_ARRAY_SIZE(buttons); ++i) {
        if (hands->buttons & buttons[i].button)
            pressed |= 1u << buttons[i].source;
    }
    for (hand = 0; hand < 2; ++hand) {
        const int stick = hand == 0 ? VR_SRC_LEFT_STICK_UP : VR_SRC_RIGHT_STICK_UP;
        if (vr_press(VR_SRC_LEFT_TRIGGER + hand, hands->trigger[hand])) pressed |= 1u << (VR_SRC_LEFT_TRIGGER + hand);
        if (vr_press(VR_SRC_LEFT_GRIP + hand, hands->grip[hand])) pressed |= 1u << (VR_SRC_LEFT_GRIP + hand);
        /* up, down, left, right */
        if (vr_press(stick, hands->stick[hand][1])) pressed |= 1u << stick;
        if (vr_press(stick + 1, -hands->stick[hand][1])) pressed |= 1u << (stick + 1);
        if (vr_press(stick + 2, -hands->stick[hand][0])) pressed |= 1u << (stick + 2);
        if (vr_press(stick + 3, hands->stick[hand][0])) pressed |= 1u << (stick + 3);
    }
    return pressed;
}

/* Each N64 input's binding (1 << VR_N64_*): its input pressed, with its
 * modifier when it has one; an input alone does not play while it plays a
 * binding of a modifier held. */
static uint32_t vr_bindings(uint32_t pressed)
{
    const struct vr_mapping *map = g_vr.cfg.map;
    uint32_t taken = 0, down = 0;
    int i;

    for (i = 0; i < VR_N64_STICK; ++i) {
        if (map[i].source != VR_SRC_NONE && map[i].modifier != VR_SRC_NONE && (pressed & (1u << map[i].modifier)))
            taken |= 1u << map[i].source;
    }
    for (i = 0; i < VR_N64_STICK; ++i) {
        const uint32_t source = 1u << map[i].source;
        if (map[i].source == VR_SRC_NONE || !(pressed & source))
            continue;
        if (map[i].modifier != VR_SRC_NONE ? (pressed & (1u << map[i].modifier)) != 0 : !(taken & source))
            down |= 1u << i;
    }
    return down;
}

/* A thumbstick as the N64 stick: a round deadzone, then RMG-Input's
 * octagonal gate, full tilt reaching its corners. */
static void vr_stick(float x, float y, int *out_x, int *out_y)
{
    const double max_radius = sqrt(2.0) * VR_DIAGONAL;
    const double distance = hypot(x, y);
    double tilt, ax, ay;

    *out_x = *out_y = 0;
    if (distance <= VR_STICK_DEADZONE)
        return;
    tilt = ((distance < 1.0 ? distance : 1.0) - VR_STICK_DEADZONE) / (1.0 - VR_STICK_DEADZONE);
    ax = x / distance * tilt * max_radius;
    ay = y / distance * tilt * max_radius;

    if (ax != 0.0 && ay != 0.0) {
        const double slope = ay / ax;
        const double bevel = (VR_AXIS_PEAK - VR_DIAGONAL) / VR_DIAGONAL;
        double edge_x = copysign(VR_AXIS_PEAK / (fabs(slope) + bevel), ax);
        const double edge_y = copysign(fmin(fabs(edge_x * slope), VR_AXIS_PEAK / (1.0 / fabs(slope) + bevel)), ay);
        edge_x = edge_y / slope;
        if (hypot(ax, ay) > hypot(edge_x, edge_y)) {
            ax = edge_x;
            ay = edge_y;
        }
    }
    if (fabs(ax) > VR_AXIS_PEAK)
        ax = copysign(VR_AXIS_PEAK, ax);
    if (fabs(ay) > VR_AXIS_PEAK)
        ay = copysign(VR_AXIS_PEAK, ay);
    *out_x = (int) ax;
    *out_y = (int) ay;
}

/* Start's input: Start when tapped, recentre when held. Neither while the
 * VR menu keeps the controllers from the game (its left menu button closes
 * it): a press then is never a tap. */
static void vr_start_input(int down, int64_t now)
{
    if (vr_menu_withholds()) {
        l_in.start_down = down;
        l_in.start_hold_done = 1;
        l_in.start_until_ns = 0;
        return;
    }
    if (down && !l_in.start_down) {
        l_in.start_down_ns = now;
        l_in.start_hold_done = 0;
    } else if (down && !l_in.start_hold_done && now - l_in.start_down_ns >= VR_START_HOLD_NS) {
        l_in.start_hold_done = 1;
        g_vr.recenter_requested = 1;
        vr_haptic(0.6f, 60000000LL);
        DebugMessage(M64MSG_INFO, "VR: view recentred (Start's input held)");
    } else if (!down && l_in.start_down && !l_in.start_hold_done) {
        l_in.start_until_ns = now + VR_START_PULSE_NS;
    }
    l_in.start_down = down;
}

#define VR_DOWN(input) ((down >> (input)) & 1u)

/* The N64 controller: each button's binding, Start's tap, the stick's stick */
static void vr_map(const struct vr_hands *hands, uint32_t down, int64_t now)
{
    BUTTONS keys;
    int x = 0, y = 0, stick;

    keys.Value = 0;
    keys.A_BUTTON = VR_DOWN(VR_N64_A);
    keys.B_BUTTON = VR_DOWN(VR_N64_B);
    keys.Z_TRIG = VR_DOWN(VR_N64_Z);
    keys.L_TRIG = VR_DOWN(VR_N64_L);
    keys.R_TRIG = VR_DOWN(VR_N64_R);
    keys.U_CBUTTON = VR_DOWN(VR_N64_C_UP);
    keys.D_CBUTTON = VR_DOWN(VR_N64_C_DOWN);
    keys.L_CBUTTON = VR_DOWN(VR_N64_C_LEFT);
    keys.R_CBUTTON = VR_DOWN(VR_N64_C_RIGHT);
    keys.U_DPAD = VR_DOWN(VR_N64_D_UP);
    keys.D_DPAD = VR_DOWN(VR_N64_D_DOWN);
    keys.L_DPAD = VR_DOWN(VR_N64_D_LEFT);
    keys.R_DPAD = VR_DOWN(VR_N64_D_RIGHT);
    keys.START_BUTTON = now < l_in.start_until_ns;

    stick = g_vr.cfg.map[VR_N64_STICK].source;
    if (stick == VR_SRC_LEFT_STICK || stick == VR_SRC_RIGHT_STICK) {
        const int hand = stick == VR_SRC_RIGHT_STICK;
        vr_stick(hands->stick[hand][0], hands->stick[hand][1], &x, &y);
    }
    keys.X_AXIS = x;
    keys.Y_AXIS = y;
    l_in.n64 = keys.Value;
}

#undef VR_DOWN

static void vr_input_update(void)
{
    const int64_t now = vr_host_time_ns();
    struct vr_hands game;
    uint32_t down;
    int readable;

    if (l_in.last_update_ns != 0 && now - l_in.last_update_ns < VR_UPDATE_NS)
        return;
    l_in.last_update_ns = now;

    if (vr_agent_hands(&l_in.hands)) {
        readable = 1;   /* an agent's (vr_agent.c) */
        if (!g_vr.sim && l_in.active && g_vr.session_running && g_vr.session_state == XR_SESSION_STATE_FOCUSED)
            vr_locate_aims(&l_in.hands);
    } else if (g_vr.sim) {
        vr_sim_hands(&l_in.hands);
        readable = 1;
    } else {
        readable = vr_read_actions(&l_in.hands);
    }
    /* an agent's aim */
    if (vr_agent_aim(&l_in.hands))
        readable = 1;
    l_in.readable = readable;

    /* the VR menu reads the hands as they are; the game, without what was
     * held when the menu closed, and mirrored for a left-handed player */
    game = l_in.hands;
    vr_menu_keep_from_game(&game);
    if (g_vr.cfg.left_handed)
        vr_mirror_hands(&game);
    down = vr_bindings(vr_sources(&game));
    if (readable) {
        vr_start_input((down >> VR_N64_START) & 1u, now);
    } else {
        /* nothing pressed, and a press of Start's input cut short is no tap */
        l_in.start_down = 0;
        l_in.start_until_ns = 0;
    }
    vr_map(&game, down, now);

    if (l_in.rumbling && now - l_in.rumble_ns >= VR_RUMBLE_RENEW_NS) {
        vr_haptic(g_vr.cfg.controller_rumble, VR_RUMBLE_NS);
        l_in.rumble_ns = now;
    }
}

/* -------------------------------------------------------------- sessions */

void vr_input_session_begin(void)
{
    XrSessionActionSetsAttachInfo attach;

    int hand;

    vr_input_clear();
    l_in.active = 0;
    l_in.aim_space[0] = l_in.aim_space[1] = XR_NULL_HANDLE;

    /* the VR menu reads them, whichever N64 controller they play */
    if (!g_vr.sim) {
        if (!vr_create_actions()) {
            DebugMessage(M64MSG_WARNING, "VR: the VR controllers cannot be read");
            return;
        }
        memset(&attach, 0, sizeof(attach));
        attach.type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
        attach.countActionSets = 1;
        attach.actionSets = &l_in.set;
        if (!vr_xr_check(g_xr.AttachSessionActionSets(g_vr.session, &attach), "xrAttachSessionActionSets"))
            return;
        for (hand = 0; hand < 2; ++hand) {
            XrActionSpaceCreateInfo space_info;
            memset(&space_info, 0, sizeof(space_info));
            space_info.type = XR_TYPE_ACTION_SPACE_CREATE_INFO;
            space_info.action = l_in.action[VR_ACT_AIM];
            space_info.subactionPath = l_in.hand_path[hand];
            space_info.poseInActionSpace.orientation.w = 1.0f;
            if (!vr_xr_check(g_xr.CreateActionSpace(g_vr.session, &space_info, &l_in.aim_space[hand]),
                             "xrCreateActionSpace"))
                l_in.aim_space[hand] = XR_NULL_HANDLE;
        }
    }
    l_in.active = 1;

    {
        const char *toggle = g_vr.cfg.left_handed ? "right" : "left";
        char mapping[512];
        if (g_vr.cfg.controller_port == 0) {
            DebugMessage(M64MSG_INFO, "VR: the VR controllers play no N64 controller ([VR] ControllerPort is 0); "
                         "the %s thumbstick's click opens the VR menu", toggle);
            return;
        }
        vr_config_describe_mapping(&g_vr.cfg, mapping, sizeof(mapping));
        DebugMessage(M64MSG_INFO, "VR: the VR controllers are N64 controller %d%s: %s; Start's input held recentres, "
                     "the %s thumbstick's click opens the VR menu; rumble %s",
                     g_vr.cfg.controller_port, g_vr.cfg.left_handed ? " (left-handed)" : "", mapping, toggle,
                     g_vr.cfg.controller_rumble > 0.0f ? "on" : "off");
    }
}

void vr_input_session_end(void)
{
    int hand;

    if (l_in.rumbling)
        vr_haptic_stop();
    for (hand = 0; hand < 2; ++hand) {
        if (l_in.aim_space[hand] != XR_NULL_HANDLE && g_xr.DestroySpace != NULL)
            g_xr.DestroySpace(l_in.aim_space[hand]);
        l_in.aim_space[hand] = XR_NULL_HANDLE;
    }
    vr_input_clear();
    l_in.active = 0;
}

void vr_input_instance_end(void)
{
    memset(&l_in, 0, sizeof(l_in));
}

void vr_input_profile_changed(void)
{
    static const char *hand_name[2] = { "left", "right" };
    int hand;

    if (g_vr.sim || !l_in.active)
        return;
    for (hand = 0; hand < 2; ++hand) {
        XrInteractionProfileState state;
        char name[XR_MAX_PATH_LENGTH];
        uint32_t length = 0;

        memset(&state, 0, sizeof(state));
        state.type = XR_TYPE_INTERACTION_PROFILE_STATE;
        if (XR_FAILED(g_xr.GetCurrentInteractionProfile(g_vr.session, l_in.hand_path[hand], &state)))
            continue;
        if (state.interactionProfile == XR_NULL_PATH)
            strcpy(name, "none");
        else if (XR_FAILED(g_xr.PathToString(g_vr.instance, state.interactionProfile, sizeof(name), &length, name)))
            strcpy(name, "unknown");
        DebugMessage(M64MSG_INFO, "VR: %s controller: %s", hand_name[hand], name);
    }
}

void vr_input_idle(void)
{
    if (!l_in.active)
        return;
    /* no vibration through a pause; the game renews it when it resumes */
    if (l_in.rumbling) {
        vr_haptic_stop();
        l_in.rumbling = 0;
    }
    vr_input_update();  /* the menu button still recentres */
}

int vr_input_menu_hands(struct vr_hands *hands)
{
    if (!l_in.active) {
        memset(hands, 0, sizeof(*hands));
        return 0;
    }
    vr_input_update();
    *hands = l_in.hands;
    return l_in.readable;
}

void vr_input_menu_opened(void)
{
    if (l_in.rumbling) {
        vr_haptic_stop();
        l_in.rumbling = 0;
    }
}

void vr_input_pulse(int hand, float amplitude, int64_t duration_ns)
{
    vr_haptic_hand(hand, amplitude, duration_ns);
}

/* ---------------------------------------------------------------- hooks */

static int vr_input_drives(int control_id)
{
    return l_in.active && g_vr.cfg.controller_port == control_id + 1;
}

int vr_controller_merge(int control_id, uint32_t *input)
{
    BUTTONS keys, vr;

    if (!vr_input_drives(control_id))
        return 0;
    vr_input_update();
    /* the VR menu has them */
    if (vr_menu_withholds())
        return 1;

    keys.Value = *input;
    vr.Value = l_in.n64;
    keys.Value |= vr.Value & VR_BUTTON_MASK;
    if (vr.X_AXIS != 0 || vr.Y_AXIS != 0) {
        keys.X_AXIS = vr.X_AXIS;
        keys.Y_AXIS = vr.Y_AXIS;
    }
    *input = keys.Value;
    return 1;
}

void vr_controller_rumble(int control_id, int on)
{
    if (!vr_input_drives(control_id) || g_vr.cfg.controller_rumble <= 0.0f)
        return;
    if (on && vr_menu_withholds())
        return;
    if (on) {
        vr_haptic(g_vr.cfg.controller_rumble, VR_RUMBLE_NS);
        l_in.rumble_ns = vr_host_time_ns();
        l_in.rumbling = 1;
    } else if (l_in.rumbling) {
        vr_haptic_stop();
        l_in.rumbling = 0;
    }
}
