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

/* The [VR] configuration section. The core reads the session and tracking keys;
 * the rendering keys (ScreenStereo, ScreenDepth, ScreenConvergence, FlatMode)
 * are read by the video plugin through the config API, and are defined here
 * so every frontend shows them. Per-game overrides (VR_* keys in the game's
 * section) are the video plugin's. */

#define M64P_CORE_PROTOTYPES 1
#include "api/callbacks.h"
#include "api/m64p_config.h"
#include "api/m64p_types.h"

#include "vr.h"
#include "vr_internal.h"

#define VR_CONFIG_VERSION 1.00f

static m64p_handle l_VRConfig = NULL;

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

    if (bSaveConfig)
        ConfigSaveSection("VR");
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
}

/* The keys that can change while a game runs (the frontend may edit them):
 * not Enabled, RenderScale (the swapchains), RecenterOnStart or ControllerPort
 * (the controllers plugged in). Returns whether one changed. */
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
    return changed;
}
