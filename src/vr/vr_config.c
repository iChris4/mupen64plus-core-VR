/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_config.c                                     *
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

/* The [VR] configuration section. The core reads the session, tracking and
 * controller keys; the rendering keys (ScreenStereo, ScreenDepth, ScreenConvergence, FlatMode)
 * are read by the video plugin through the config API, and are defined here
 * so every frontend shows them. Per-game overrides (VR_* keys in the game's
 * section) are the video plugin's. */

#define M64P_CORE_PROTOTYPES 1
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "api/callbacks.h"
#include "api/m64p_config.h"
#include "api/m64p_types.h"

#include "vr.h"
#include "vr_internal.h"

#define VR_CONFIG_VERSION 1.00f

static m64p_handle l_VRConfig = NULL;

/* The VR inputs' names in the Map* keys (enum vr_source) */
static const char *const l_source_names[VR_SRC_COUNT] = {
    "",
    "A", "B", "X", "Y", "Menu", "RightStickClick",
    "LeftTrigger", "RightTrigger", "LeftGrip", "RightGrip",
    "LeftStickUp", "LeftStickDown", "LeftStickLeft", "LeftStickRight",
    "RightStickUp", "RightStickDown", "RightStickLeft", "RightStickRight",
    "LeftStick", "RightStick",
};

/* The Map* keys (enum vr_n64_input), with their defaults: the mapping the VR
 * controllers had before it could be changed */
static const struct {
    const char *key;
    const char *def;
} l_map_keys[VR_N64_COUNT] = {
    { "MapA", "A" },
    { "MapB", "B" },
    { "MapZ", "LeftTrigger" },
    { "MapL", "LeftGrip" },
    { "MapR", "RightTrigger" },
    { "MapStart", "Menu" },
    { "MapCUp", "RightStickUp" },
    { "MapCDown", "RightStickDown" },
    { "MapCLeft", "RightStickLeft" },
    { "MapCRight", "RightStickRight" },
    { "MapDUp", "RightGrip+RightStickUp" },
    { "MapDDown", "RightGrip+RightStickDown" },
    { "MapDLeft", "RightGrip+RightStickLeft" },
    { "MapDRight", "RightGrip+RightStickRight" },
    { "MapStick", "LeftStick" },
};

#define VR_MAP_BUTTON_HELP "VR input that plays this N64 button: A, B, X, Y, Menu, RightStickClick, LeftTrigger, " \
    "RightTrigger, LeftGrip, RightGrip, LeftStickUp (Down, Left, Right), RightStickUp (...), or two held " \
    "together as Modifier+Input (RightGrip+RightStickUp); empty = none. Named for a right-handed player " \
    "(see LeftHanded)"
#define VR_MAP_START_HELP VR_MAP_BUTTON_HELP ". Start's input also recentres the view when held"
#define VR_MAP_STICK_HELP "VR thumbstick that plays the N64 analog stick: LeftStick or RightStick; empty = none"

/* the N64 inputs' names in the log (enum vr_n64_input) */
static const char *const l_n64_names[VR_N64_COUNT] = {
    "A", "B", "Z", "L", "R", "Start", "C up", "C down", "C left", "C right",
    "D-pad up", "D-pad down", "D-pad left", "D-pad right", "stick",
};

/* the text last warned about, for each key (it is read every second) */
static char l_warned[VR_N64_COUNT][64];

static float clampf(float value, float lo, float hi)
{
    return value < lo ? lo : (value > hi ? hi : value);
}

void vr_set_core_defaults(void)
{
    float version;
    int bSaveConfig = 0;

    vr_agent_init();
    vr_menu_init();

    if (ConfigOpenSection("VR", &l_VRConfig) != M64ERR_SUCCESS || l_VRConfig == NULL)
    {
        DebugMessage(M64MSG_ERROR, "VR: couldn't open config section 'VR'");
        l_VRConfig = NULL;
        return;
    }

    if (ConfigGetParameter(l_VRConfig, "Version", M64TYPE_FLOAT, &version, sizeof(float)) != M64ERR_SUCCESS)
    {
        bSaveConfig = 1;
    }
    else if ((int) version != (int) VR_CONFIG_VERSION)
    {
        DebugMessage(M64MSG_WARNING, "VR: incompatible version %.2f in config section 'VR': resetting to defaults", version);
        ConfigDeleteSection("VR");
        ConfigOpenSection("VR", &l_VRConfig);
        bSaveConfig = 1;
    }

    ConfigSetDefaultFloat(l_VRConfig, "Version", VR_CONFIG_VERSION, "Mupen64Plus VR config parameter set version number. Please don't change this version number.");
    ConfigSetDefaultBool(l_VRConfig, "Enabled", 0, "Render to an OpenXR headset when the video plugin supports it");
    ConfigSetDefaultInt(l_VRConfig, "TrackingMode", VR_TRACKING_6DOF, "Head tracking: 0 = rotation and position (6DoF), 1 = rotation only (3DoF), 2 = none, the picture follows the head");
    ConfigSetDefaultFloat(l_VRConfig, "UnitsPerMeter", 100.0f, "Game units per metre in immersive 3D (world scale); depends on the game");
    ConfigSetDefaultFloat(l_VRConfig, "CameraHeight", 0.0f, "Raises the game camera in immersive 3D, in metres");
    ConfigSetDefaultFloat(l_VRConfig, "CameraForward", 0.0f, "Moves the game camera forward in immersive 3D, in metres");
    ConfigSetDefaultFloat(l_VRConfig, "ScreenDistance", 2.0f, "Distance of the virtual screen, in metres");
    ConfigSetDefaultFloat(l_VRConfig, "ScreenHeight", 1.5f, "Height of the virtual screen, in metres");
    ConfigSetDefaultFloat(l_VRConfig, "RenderScale", 1.0f, "Multiplier on the headset's recommended per-eye resolution");
    ConfigSetDefaultBool(l_VRConfig, "RecenterOnStart", 1, "Make the head pose at session start the home position and forward direction");
    ConfigSetDefaultBool(l_VRConfig, "ScreenStereo", 1, "Show the game in 3D on the virtual screen (each eye rendered separately)");
    ConfigSetDefaultFloat(l_VRConfig, "ScreenDepth", 0.6f, "Depth on the virtual screen: parallax at infinity as a fraction of the eye distance (0 = flat, below 1)");
    ConfigSetDefaultFloat(l_VRConfig, "ScreenConvergence", 0.0f, "Depth that appears on the virtual screen plane, in game units; 0 = automatic");
    ConfigSetDefaultInt(l_VRConfig, "FlatMode", 0, "0 = immersive 3D when the frame allows it, 1 = always on the virtual screen, 2 = never fall back to the screen");
    ConfigSetDefaultInt(l_VRConfig, "ControllerPort", 1, "N64 controller the VR controllers play as, 1 to 4, on top of the input plugin's settings for it; 0 = not used");
    ConfigSetDefaultFloat(l_VRConfig, "ControllerRumble", 0.8f, "Vibration of the VR controllers when the game runs the rumble pak (chosen in the input plugin), 0 to 1; 0 = off");
    ConfigSetDefaultBool(l_VRConfig, "LeftHanded", 0, "Swap the VR controllers' hands for the game (the Map* keys stay named for a right-handed player); the right thumbstick's click then opens the VR menu");
    {
        int i;
        for (i = 0; i < VR_N64_COUNT; ++i)
            ConfigSetDefaultString(l_VRConfig, l_map_keys[i].key, l_map_keys[i].def,
                                   i == VR_N64_STICK ? VR_MAP_STICK_HELP
                                   : (i == VR_N64_START ? VR_MAP_START_HELP : VR_MAP_BUTTON_HELP));
    }

    if (bSaveConfig)
        ConfigSaveSection("VR");
}

/* A name of l_source_names (any case, spaces around it ignored): its
 * VR_SRC_*, -1 when unknown. */
static int parse_source(const char *text, size_t length)
{
    int i;
    while (length > 0 && isspace((unsigned char) *text)) {
        ++text;
        --length;
    }
    while (length > 0 && isspace((unsigned char) text[length - 1]))
        --length;
    for (i = 0; i < VR_SRC_COUNT; ++i) {
        const char *name = l_source_names[i];
        if (strlen(name) == length) {
            size_t j;
            for (j = 0; j < length && tolower((unsigned char) text[j]) == tolower((unsigned char) name[j]); ++j)
                ;
            if (j == length)
                return i;
        }
    }
    return -1;
}

/* A Map* value: "Input", "Modifier+Input" or empty. 0 when it is not one for
 * this N64 input. */
static int parse_mapping(int input, const char *text, struct vr_mapping *mapping)
{
    const char *plus = strchr(text, '+');
    const int is_stick = input == VR_N64_STICK;
    int source, modifier = VR_SRC_NONE;

    if (plus != NULL) {
        modifier = parse_source(text, (size_t) (plus - text));
        source = parse_source(plus + 1, strlen(plus + 1));
        if (is_stick || modifier <= VR_SRC_NONE || modifier >= VR_SRC_LEFT_STICK || modifier == source)
            return 0;
    } else {
        source = parse_source(text, strlen(text));
    }
    if (source < 0)
        return 0;
    if (source != VR_SRC_NONE && is_stick != (source >= VR_SRC_LEFT_STICK))
        return 0;
    if (source == VR_SRC_NONE && modifier != VR_SRC_NONE)
        return 0;
    mapping->source = source;
    mapping->modifier = modifier;
    return 1;
}

static void load_mapping(struct vr_config *cfg)
{
    int i;

    for (i = 0; i < VR_N64_COUNT; ++i) {
        const char *text = l_VRConfig != NULL ? ConfigGetParamString(l_VRConfig, l_map_keys[i].key) : NULL;
        if (text == NULL)
            text = l_map_keys[i].def;
        if (parse_mapping(i, text, &cfg->map[i])) {
            l_warned[i][0] = '\0';
            continue;
        }
        if (strncmp(l_warned[i], text, sizeof(l_warned[i]) - 1) != 0) {
            DebugMessage(M64MSG_WARNING, "VR: [VR] %s = \"%s\" is not a VR input for it: \"%s\" plays it",
                         l_map_keys[i].key, text, l_map_keys[i].def);
            strncpy(l_warned[i], text, sizeof(l_warned[i]) - 1);
            l_warned[i][sizeof(l_warned[i]) - 1] = '\0';
        }
        parse_mapping(i, l_map_keys[i].def, &cfg->map[i]);
    }
}

void vr_config_describe_mapping(const struct vr_config *cfg, char *text, size_t size)
{
    size_t used = 0;
    int i;

    if (size == 0)
        return;
    text[0] = '\0';
    for (i = 0; i < VR_N64_COUNT && used < size; ++i) {
        const struct vr_mapping *map = &cfg->map[i];
        int written;
        if (map->source == VR_SRC_NONE)
            written = snprintf(text + used, size - used, "%s%s = none", i ? ", " : "", l_n64_names[i]);
        else if (map->modifier != VR_SRC_NONE)
            written = snprintf(text + used, size - used, "%s%s = %s+%s", i ? ", " : "", l_n64_names[i],
                               l_source_names[map->modifier], l_source_names[map->source]);
        else
            written = snprintf(text + used, size - used, "%s%s = %s", i ? ", " : "", l_n64_names[i],
                               l_source_names[map->source]);
        if (written < 0)
            break;
        used += (size_t) written;
    }
}

int vr_is_enabled(void)
{
    if (l_VRConfig == NULL)
        return 0;
    return ConfigGetParamBool(l_VRConfig, "Enabled") != 0;
}

void vr_config_load(struct vr_config *cfg)
{
    cfg->enabled = vr_is_enabled();
    if (l_VRConfig == NULL)
    {
        cfg->tracking_mode = VR_TRACKING_6DOF;
        cfg->units_per_meter = 100.0f;
        cfg->camera_height = 0.0f;
        cfg->camera_forward = 0.0f;
        cfg->screen_distance = 2.0f;
        cfg->screen_height = 1.5f;
        cfg->render_scale = 1.0f;
        cfg->recenter_on_start = 1;
        cfg->controller_port = 1;
        cfg->controller_rumble = 0.8f;
        cfg->left_handed = 0;
        load_mapping(cfg);
        return;
    }

    cfg->tracking_mode = ConfigGetParamInt(l_VRConfig, "TrackingMode");
    if (cfg->tracking_mode < VR_TRACKING_6DOF || cfg->tracking_mode > VR_TRACKING_NONE)
        cfg->tracking_mode = VR_TRACKING_6DOF;
    cfg->units_per_meter = clampf(ConfigGetParamFloat(l_VRConfig, "UnitsPerMeter"), 0.001f, 100000.0f);
    cfg->camera_height = clampf(ConfigGetParamFloat(l_VRConfig, "CameraHeight"), -10.0f, 10.0f);
    cfg->camera_forward = clampf(ConfigGetParamFloat(l_VRConfig, "CameraForward"), -10.0f, 10.0f);
    cfg->screen_distance = clampf(ConfigGetParamFloat(l_VRConfig, "ScreenDistance"), 0.3f, 50.0f);
    cfg->screen_height = clampf(ConfigGetParamFloat(l_VRConfig, "ScreenHeight"), 0.1f, 50.0f);
    cfg->render_scale = clampf(ConfigGetParamFloat(l_VRConfig, "RenderScale"), 0.25f, 4.0f);
    cfg->recenter_on_start = ConfigGetParamBool(l_VRConfig, "RecenterOnStart") != 0;
    cfg->controller_port = ConfigGetParamInt(l_VRConfig, "ControllerPort");
    if (cfg->controller_port < 0 || cfg->controller_port > 4)
        cfg->controller_port = 1;
    cfg->controller_rumble = clampf(ConfigGetParamFloat(l_VRConfig, "ControllerRumble"), 0.0f, 1.0f);
    cfg->left_handed = ConfigGetParamBool(l_VRConfig, "LeftHanded") != 0;
    load_mapping(cfg);
}

/* The keys that can change while a game runs (the frontend may edit them):
 * not Enabled, RenderScale (the swapchains), RecenterOnStart or ControllerPort
 * (the controllers plugged in). Returns whether one changed, but for the
 * controller mapping (LeftHanded, Map*), logged here. */
int vr_config_reload_live(struct vr_config *cfg)
{
    struct vr_config fresh;
    int changed;

    if (l_VRConfig == NULL)
        return 0;
    vr_config_load(&fresh);
    changed = fresh.tracking_mode != cfg->tracking_mode
           || fresh.units_per_meter != cfg->units_per_meter
           || fresh.camera_height != cfg->camera_height
           || fresh.camera_forward != cfg->camera_forward
           || fresh.screen_distance != cfg->screen_distance
           || fresh.screen_height != cfg->screen_height
           || fresh.controller_rumble != cfg->controller_rumble;
    cfg->tracking_mode = fresh.tracking_mode;
    cfg->units_per_meter = fresh.units_per_meter;
    cfg->camera_height = fresh.camera_height;
    cfg->camera_forward = fresh.camera_forward;
    cfg->screen_distance = fresh.screen_distance;
    cfg->screen_height = fresh.screen_height;
    cfg->controller_rumble = fresh.controller_rumble;
    if (fresh.left_handed != cfg->left_handed || memcmp(fresh.map, cfg->map, sizeof(cfg->map)) != 0) {
        char mapping[512];
        memcpy(cfg->map, fresh.map, sizeof(cfg->map));
        cfg->left_handed = fresh.left_handed;
        vr_config_describe_mapping(cfg, mapping, sizeof(mapping));
        DebugMessage(M64MSG_INFO, "VR: controller mapping changed%s: %s", cfg->left_handed ? " (left-handed)" : "",
                     mapping);
    }
    return changed;
}
