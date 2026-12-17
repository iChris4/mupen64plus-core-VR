/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * *
 *   Mupen64plus-core - vr/vr_session.c                                    *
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

/* The OpenXR host: loader, instance, session, swapchains, frame loop and the
 * VR_* functions exported to video plugins.
 *
 * Frame loop. The headset runs at its own rate (72 to 144 Hz, or less when
 * the runtime throttles), the game at 50/60 VI per second, everything on the
 * emulation thread, which owns the GL context. A headset frame is cycled
 * (the open one ended, the next waited for, begun and its views located)
 * whenever one is due: in the speed limiter's sleep (vr_pace_ms), at each VI
 * (vr_frame_tick) and while paused (vr_idle_frame). xrWaitFrame is called
 * only shortly before the runtime is expected to return from it, so it never
 * holds emulation for long.
 *
 * A frame is ended as soon as it is begun, with the newest pictures, never
 * held open for the game's next one: SteamVR takes the time from xrWaitFrame
 * to xrEndFrame for the application's frame time. And xrWaitFrame must come
 * before the runtime's wake-up point: SteamVR returns at once to a later call,
 * with the next display time it can still make, and takes the frame for a
 * late one; the next call, counted from that late return, is as late, until
 * the margin grows (vr_note_wait). Frames held open, then late, had SteamVR
 * throttle F-Zero X to a quarter of 90 Hz while the game made 60 pictures a
 * second.
 *
 *   gfx.updateScreen -> plugin: acquire, draw, release, VR_Submit, which keeps
 *                       the pictures for the next frame
 *   frames the plugin presents nothing new for show its last pictures again,
 *   which the compositor reprojects
 *
 * The views are located for the display time of the next frame, which shows
 * the pictures drawn from them. The submitted pose is always the one the
 * plugin rendered with. */

#define M64P_CORE_PROTOTYPES 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <dlfcn.h>
#include <time.h>
#endif

#include "api/callbacks.h"
#include "api/m64p_types.h"
#include "api/m64p_vr.h"
#include "main/version.h"

#include "vr.h"
#include "vr_internal.h"

#define VR_GL_SRGB8_ALPHA8 0x8C43
#define VR_GL_RGBA8        0x8058
#define VR_GL_RGB10_A2     0x8059

struct vr_state g_vr;
struct vr_xr_functions g_xr;

static unsigned int l_EndFrameErrors = 0;

/* Pacing statistics, logged every VR_STATS_PERIOD_NS */
#define VR_STATS_PERIOD_NS 30000000000LL
static struct {
    int64_t start_ns;
    uint64_t frames, pictures, vis;
    int64_t held_ns;            /* emulation held by xrWaitFrame at a VI */
    int64_t longest_gap_ns;     /* between two frames ended */
    int64_t last_end_ns;
    uint64_t waits, waits_at_once;  /* xrWaitFrame calls; those that returned within 0.5 ms */
    int64_t blocked_ns;         /* in xrWaitFrame */
    uint64_t steps[5];          /* display time advance from the previous frame, in display periods: 1, 2, 3, 4 or more (0: other) */
    int64_t open_ns, open_max_ns;   /* from xrWaitFrame's return to xrEndFrame */
    uint64_t open_late;         /* frames ended more than a display period after xrWaitFrame returned */
    int64_t busy_ns, busy_max_ns;   /* emulation between two speed limiter sleeps */
    int64_t end_ns, end_max_ns;     /* in xrEndFrame */
    int64_t image_ns, image_max_ns; /* in xrAcquireSwapchainImage and xrWaitSwapchainImage */
    uint64_t images;
    int64_t pace_exit_ns;       /* when the last speed limiter sleep ended */
    int64_t picture_ns, picture_max_ns;  /* from VR_GetFrame to VR_Submit */
    int64_t picture_start_ns;
} l_stats;

/* When the [VR] keys that can change while a game runs are read again */
static int64_t l_next_config_ns = 0;

/* ---------------------------------------------------------------- helpers */

int vr_xr_check(XrResult result, const char *what)
{
    char text[XR_MAX_RESULT_STRING_SIZE];

    if (XR_SUCCEEDED(result))
        return 1;

    text[0] = '\0';
    if (g_vr.instance == XR_NULL_HANDLE || g_xr.ResultToString == NULL
        || XR_FAILED(g_xr.ResultToString(g_vr.instance, result, text)))
        snprintf(text, sizeof(text), "XrResult %d", (int) result);

    DebugMessage(M64MSG_ERROR, "VR: %s failed: %s", what, text);
    return 0;
}

int64_t vr_host_time_ns(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    if (frequency.QuadPart == 0)
        QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    return (int64_t) ((double) now.QuadPart * 1e9 / (double) frequency.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000000000LL + ts.tv_nsec;
#endif
}

void vr_sleep_ms(unsigned int ms)
{
#if defined(_WIN32)
    Sleep(ms);
#else
    struct timespec ts = { ms / 1000, (long) (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
#endif
}

static const char *vr_state_name(XrSessionState state)
{
    switch (state) {
    case XR_SESSION_STATE_IDLE: return "IDLE";
    case XR_SESSION_STATE_READY: return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED: return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE: return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED: return "FOCUSED";
    case XR_SESSION_STATE_STOPPING: return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING: return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING: return "EXITING";
    default: return "UNKNOWN";
    }
}

/* ----------------------------------------------------------------- loader */

static PFN_xrVoidFunction vr_get_proc(XrInstance instance, const char *name)
{
    PFN_xrVoidFunction function = NULL;
    if (g_xr.GetInstanceProcAddr == NULL || XR_FAILED(g_xr.GetInstanceProcAddr(instance, name, &function)))
        return NULL;
    return function;
}

#define VR_LOAD(instance, name) (g_xr.name = (PFN_xr##name) vr_get_proc((instance), "xr" #name))

static void vr_unload_loader(void)
{
    if (g_vr.loader != NULL) {
#if defined(_WIN32)
        FreeLibrary((HMODULE) g_vr.loader);
#else
        dlclose(g_vr.loader);
#endif
    }
    g_vr.loader = NULL;
    memset(&g_xr, 0, sizeof(g_xr));
}

static int vr_load_loader(void)
{
#if defined(_WIN32)
    static const char *names[] = { "openxr_loader.dll", "libopenxr_loader.dll" };
#else
    static const char *names[] = { "libopenxr_loader.so.1", "libopenxr_loader.so" };
#endif
    size_t i;

    if (g_vr.loader != NULL)
        return 1;

    for (i = 0; i < sizeof(names) / sizeof(names[0]) && g_vr.loader == NULL; ++i) {
#if defined(_WIN32)
        g_vr.loader = (void *) LoadLibraryA(names[i]);
#else
        g_vr.loader = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
#endif
    }
    if (g_vr.loader == NULL) {
        DebugMessage(M64MSG_WARNING, "VR: OpenXR loader (%s) not found next to the executable", names[0]);
        return 0;
    }

#if defined(_WIN32)
    g_xr.GetInstanceProcAddr = (PFN_xrGetInstanceProcAddr) (void (*)(void))
        GetProcAddress((HMODULE) g_vr.loader, "xrGetInstanceProcAddr");
#else
    g_xr.GetInstanceProcAddr = (PFN_xrGetInstanceProcAddr) dlsym(g_vr.loader, "xrGetInstanceProcAddr");
#endif
    if (g_xr.GetInstanceProcAddr == NULL
        || !VR_LOAD(XR_NULL_HANDLE, EnumerateInstanceExtensionProperties)
        || !VR_LOAD(XR_NULL_HANDLE, CreateInstance)) {
        DebugMessage(M64MSG_ERROR, "VR: the OpenXR loader is unusable");
        vr_unload_loader();
        return 0;
    }
    return 1;
}

/* --------------------------------------------------------------- instance */

static int vr_load_instance_functions(XrInstance instance)
{
    return VR_LOAD(instance, DestroyInstance)
        && VR_LOAD(instance, GetInstanceProperties)
        && VR_LOAD(instance, ResultToString)
        && VR_LOAD(instance, GetSystem)
        && VR_LOAD(instance, GetSystemProperties)
        && VR_LOAD(instance, EnumerateViewConfigurationViews)
        && VR_LOAD(instance, CreateSession)
        && VR_LOAD(instance, DestroySession)
        && VR_LOAD(instance, BeginSession)
        && VR_LOAD(instance, EndSession)
        && VR_LOAD(instance, RequestExitSession)
        && VR_LOAD(instance, PollEvent)
        && VR_LOAD(instance, CreateReferenceSpace)
        && VR_LOAD(instance, DestroySpace)
        && VR_LOAD(instance, EnumerateSwapchainFormats)
        && VR_LOAD(instance, CreateSwapchain)
        && VR_LOAD(instance, DestroySwapchain)
        && VR_LOAD(instance, EnumerateSwapchainImages)
        && VR_LOAD(instance, AcquireSwapchainImage)
        && VR_LOAD(instance, WaitSwapchainImage)
        && VR_LOAD(instance, ReleaseSwapchainImage)
        && VR_LOAD(instance, WaitFrame)
        && VR_LOAD(instance, BeginFrame)
        && VR_LOAD(instance, EndFrame)
        && VR_LOAD(instance, LocateViews)
#if defined(XR_USE_GRAPHICS_API_OPENGL)
        && VR_LOAD(instance, GetOpenGLGraphicsRequirementsKHR)
#endif
        ;
}

/* Every runtime has them, but the VR controllers are optional (vr_input.c). */
static int vr_load_action_functions(XrInstance instance)
{
    return VR_LOAD(instance, StringToPath)
        && VR_LOAD(instance, PathToString)
        && VR_LOAD(instance, CreateActionSet)
        && VR_LOAD(instance, CreateAction)
        && VR_LOAD(instance, SuggestInteractionProfileBindings)
        && VR_LOAD(instance, AttachSessionActionSets)
        && VR_LOAD(instance, GetCurrentInteractionProfile)
        && VR_LOAD(instance, SyncActions)
        && VR_LOAD(instance, GetActionStateBoolean)
        && VR_LOAD(instance, GetActionStateFloat)
        && VR_LOAD(instance, GetActionStateVector2f)
        && VR_LOAD(instance, ApplyHapticFeedback)
        && VR_LOAD(instance, StopHapticFeedback)
        && VR_LOAD(instance, CreateActionSpace)
        && VR_LOAD(instance, LocateSpace);
}

static int vr_create_instance(void)
{
#if defined(XR_USE_GRAPHICS_API_OPENGL)
    const char *required = XR_KHR_OPENGL_ENABLE_EXTENSION_NAME;
#else
    const char *required = NULL;
#endif
    const char *extensions[1];
    uint32_t count = 0, i;
    XrExtensionProperties *properties;
    XrInstanceCreateInfo create_info;
    XrInstanceProperties instance_properties;
    int found = 0;
    XrResult result;

    if (g_vr.instance != XR_NULL_HANDLE)
        return 1;
    if (required == NULL) {
        DebugMessage(M64MSG_WARNING, "VR: no OpenXR graphics binding on this platform yet");
        return 0;
    }
    if (!vr_load_loader())
        return 0;

    result = g_xr.EnumerateInstanceExtensionProperties(NULL, 0, &count, NULL);
    if (XR_FAILED(result) || count == 0) {
        DebugMessage(M64MSG_WARNING, "VR: no OpenXR runtime is available (XrResult %d)", (int) result);
        return 0;
    }
    properties = (XrExtensionProperties *) calloc(count, sizeof(XrExtensionProperties));
    if (properties == NULL)
        return 0;
    for (i = 0; i < count; ++i)
        properties[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    result = g_xr.EnumerateInstanceExtensionProperties(NULL, count, &count, properties);
    for (i = 0; XR_SUCCEEDED(result) && i < count; ++i) {
        if (strcmp(properties[i].extensionName, required) == 0)
            found = 1;
    }
    free(properties);
    if (!found) {
        DebugMessage(M64MSG_WARNING, "VR: the active OpenXR runtime has no %s (SteamVR has it)", required);
        return 0;
    }
    extensions[0] = required;

    memset(&create_info, 0, sizeof(create_info));
    create_info.type = XR_TYPE_INSTANCE_CREATE_INFO;
    strncpy(create_info.applicationInfo.applicationName, "Mupen64Plus", XR_MAX_APPLICATION_NAME_SIZE - 1);
    create_info.applicationInfo.applicationVersion = MUPEN_CORE_VERSION;
    strncpy(create_info.applicationInfo.engineName, "mupen64plus-core", XR_MAX_ENGINE_NAME_SIZE - 1);
    create_info.applicationInfo.engineVersion = MUPEN_CORE_VERSION;
    create_info.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    create_info.enabledExtensionCount = 1;
    create_info.enabledExtensionNames = extensions;

    result = g_xr.CreateInstance(&create_info, &g_vr.instance);
    if (result == XR_ERROR_API_VERSION_UNSUPPORTED) {
        create_info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        result = g_xr.CreateInstance(&create_info, &g_vr.instance);
    }
    if (XR_FAILED(result)) {
        DebugMessage(M64MSG_ERROR, "VR: xrCreateInstance failed: XrResult %d", (int) result);
        g_vr.instance = XR_NULL_HANDLE;
        return 0;
    }

    if (!vr_load_instance_functions(g_vr.instance)) {
        DebugMessage(M64MSG_ERROR, "VR: the OpenXR runtime lacks required functions");
        if (g_xr.DestroyInstance != NULL)
            g_xr.DestroyInstance(g_vr.instance);
        g_vr.instance = XR_NULL_HANDLE;
        return 0;
    }
    g_vr.have_actions = vr_load_action_functions(g_vr.instance);
    if (!g_vr.have_actions)
        DebugMessage(M64MSG_WARNING, "VR: the OpenXR runtime lacks the action functions: no VR controllers");

    memset(&instance_properties, 0, sizeof(instance_properties));
    instance_properties.type = XR_TYPE_INSTANCE_PROPERTIES;
    if (XR_SUCCEEDED(g_xr.GetInstanceProperties(g_vr.instance, &instance_properties))) {
        DebugMessage(M64MSG_INFO, "VR: OpenXR runtime %s %u.%u.%u, API %u.%u",
                     instance_properties.runtimeName,
                     XR_VERSION_MAJOR(instance_properties.runtimeVersion),
                     XR_VERSION_MINOR(instance_properties.runtimeVersion),
                     XR_VERSION_PATCH(instance_properties.runtimeVersion),
                     XR_VERSION_MAJOR(create_info.applicationInfo.apiVersion),
                     XR_VERSION_MINOR(create_info.applicationInfo.apiVersion));
    }
    return 1;
}

static void vr_destroy_instance(void)
{
    vr_input_instance_end();
    if (g_vr.instance != XR_NULL_HANDLE && g_xr.DestroyInstance != NULL)
        g_xr.DestroyInstance(g_vr.instance);
    g_vr.instance = XR_NULL_HANDLE;
    g_vr.system = XR_NULL_SYSTEM_ID;
}

static int vr_get_system(void)
{
    XrSystemGetInfo get_info;
    XrSystemProperties properties;
    XrResult result;

    memset(&get_info, 0, sizeof(get_info));
    get_info.type = XR_TYPE_SYSTEM_GET_INFO;
    get_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    result = g_xr.GetSystem(g_vr.instance, &get_info, &g_vr.system);
    if (result == XR_ERROR_FORM_FACTOR_UNAVAILABLE) {
        DebugMessage(M64MSG_WARNING, "VR: no headset is connected");
        return 0;
    }
    if (!vr_xr_check(result, "xrGetSystem"))
        return 0;

    memset(&properties, 0, sizeof(properties));
    properties.type = XR_TYPE_SYSTEM_PROPERTIES;
    if (XR_SUCCEEDED(g_xr.GetSystemProperties(g_vr.instance, g_vr.system, &properties)))
        DebugMessage(M64MSG_INFO, "VR: headset %s", properties.systemName);
    return 1;
}

/* ---------------------------------------------------------------- session */

static int vr_create_session(m64p_vr_gfx_api api, const void *binding)
{
    union { uint64_t align; unsigned char bytes[256]; } binding_storage;
    XrSessionCreateInfo create_info;
    XrReferenceSpaceCreateInfo space_info;
    int major, minor;

    if (api != M64VR_GFX_OPENGL) {
        DebugMessage(M64MSG_WARNING, "VR: only OpenGL plugins are supported so far");
        return 0;
    }

#if defined(XR_USE_GRAPHICS_API_OPENGL)
    {
        /* Mandatory before xrCreateSession. */
        XrGraphicsRequirementsOpenGLKHR requirements;
        memset(&requirements, 0, sizeof(requirements));
        requirements.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR;
        if (!vr_xr_check(g_xr.GetOpenGLGraphicsRequirementsKHR(g_vr.instance, g_vr.system, &requirements),
                         "xrGetOpenGLGraphicsRequirementsKHR"))
            return 0;
        vr_gl_get_version(&major, &minor);
        DebugMessage(M64MSG_INFO, "VR: OpenGL %d.%d; the runtime supports %u.%u to %u.%u",
                     major, minor,
                     XR_VERSION_MAJOR(requirements.minApiVersionSupported), XR_VERSION_MINOR(requirements.minApiVersionSupported),
                     XR_VERSION_MAJOR(requirements.maxApiVersionSupported), XR_VERSION_MINOR(requirements.maxApiVersionSupported));
        if (XR_MAKE_VERSION(major, minor, 0) < requirements.minApiVersionSupported)
            DebugMessage(M64MSG_WARNING, "VR: the OpenGL context is older than the runtime asks for; trying anyway");
    }
#endif

    if (binding == NULL && !vr_gl_fill_binding(&binding_storage, sizeof(binding_storage), &binding)) {
        DebugMessage(M64MSG_ERROR, "VR: VR_Init needs the plugin's OpenGL context to be current");
        return 0;
    }

    memset(&create_info, 0, sizeof(create_info));
    create_info.type = XR_TYPE_SESSION_CREATE_INFO;
    create_info.next = binding;
    create_info.systemId = g_vr.system;
    if (!vr_xr_check(g_xr.CreateSession(g_vr.instance, &create_info, &g_vr.session), "xrCreateSession")) {
        g_vr.session = XR_NULL_HANDLE;
        return 0;
    }
    DebugMessage(M64MSG_INFO, "VR: OpenXR session made with GL context %p current", vr_gl_current_context());

    memset(&space_info, 0, sizeof(space_info));
    space_info.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    space_info.poseInReferenceSpace.orientation.w = 1.0f;
    if (!vr_xr_check(g_xr.CreateReferenceSpace(g_vr.session, &space_info, &g_vr.local_space), "xrCreateReferenceSpace"))
        return 0;

    g_vr.session_state = XR_SESSION_STATE_IDLE;
    return 1;
}

static int vr_create_swapchains(void)
{
    static const int64_t preferred[] = { VR_GL_SRGB8_ALPHA8, VR_GL_RGBA8, VR_GL_RGB10_A2 };
    XrViewConfigurationView config_views[2];
    int64_t formats[64];
    uint32_t count = 0, i, eye, width, height, max_width, max_height;
    size_t p;

    memset(config_views, 0, sizeof(config_views));
    config_views[0].type = config_views[1].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    if (!vr_xr_check(g_xr.EnumerateViewConfigurationViews(g_vr.instance, g_vr.system,
            XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &count, config_views), "xrEnumerateViewConfigurationViews"))
        return 0;
    if (count != 2) {
        DebugMessage(M64MSG_ERROR, "VR: the headset has %u views, 2 expected", count);
        return 0;
    }

    width = config_views[0].recommendedImageRectWidth > config_views[1].recommendedImageRectWidth
          ? config_views[0].recommendedImageRectWidth : config_views[1].recommendedImageRectWidth;
    height = config_views[0].recommendedImageRectHeight > config_views[1].recommendedImageRectHeight
           ? config_views[0].recommendedImageRectHeight : config_views[1].recommendedImageRectHeight;
    max_width = config_views[0].maxImageRectWidth < config_views[1].maxImageRectWidth
              ? config_views[0].maxImageRectWidth : config_views[1].maxImageRectWidth;
    max_height = config_views[0].maxImageRectHeight < config_views[1].maxImageRectHeight
               ? config_views[0].maxImageRectHeight : config_views[1].maxImageRectHeight;
    width = (uint32_t) (width * g_vr.cfg.render_scale + 0.5f);
    height = (uint32_t) (height * g_vr.cfg.render_scale + 0.5f);
    if (max_width > 0 && width > max_width) width = max_width;
    if (max_height > 0 && height > max_height) height = max_height;
    if (width < 64) width = 64;
    if (height < 64) height = 64;

    if (!vr_xr_check(g_xr.EnumerateSwapchainFormats(g_vr.session, 64, &count, formats), "xrEnumerateSwapchainFormats"))
        return 0;
    g_vr.sc_format = 0;
    for (p = 0; p < sizeof(preferred) / sizeof(preferred[0]) && g_vr.sc_format == 0; ++p) {
        for (i = 0; i < count; ++i) {
            if (formats[i] == preferred[p]) {
                g_vr.sc_format = preferred[p];
                break;
            }
        }
    }
    if (g_vr.sc_format == 0) {
        DebugMessage(M64MSG_ERROR, "VR: the runtime offers no RGBA8 swapchain format");
        return 0;
    }
    g_vr.sc_srgb = (g_vr.sc_format == VR_GL_SRGB8_ALPHA8);

    for (eye = 0; eye < 2; ++eye) {
        XrSwapchainCreateInfo create_info;
        XrSwapchainImageOpenGLKHR images[VR_MAX_SWAPCHAIN_IMAGES];

        memset(&create_info, 0, sizeof(create_info));
        create_info.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
        create_info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        create_info.format = g_vr.sc_format;
        create_info.sampleCount = 1;
        create_info.width = width;
        create_info.height = height;
        create_info.faceCount = 1;
        create_info.arraySize = 1;
        create_info.mipCount = 1;
        if (!vr_xr_check(g_xr.CreateSwapchain(g_vr.session, &create_info, &g_vr.swapchain[eye]), "xrCreateSwapchain")) {
            g_vr.swapchain[eye] = XR_NULL_HANDLE;
            return 0;
        }

        memset(images, 0, sizeof(images));
        for (i = 0; i < VR_MAX_SWAPCHAIN_IMAGES; ++i)
            images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR;
        if (!vr_xr_check(g_xr.EnumerateSwapchainImages(g_vr.swapchain[eye], 0, &count, NULL), "xrEnumerateSwapchainImages"))
            return 0;
        if (count == 0 || count > VR_MAX_SWAPCHAIN_IMAGES) {
            DebugMessage(M64MSG_ERROR, "VR: unexpected swapchain image count %u", count);
            return 0;
        }
        if (!vr_xr_check(g_xr.EnumerateSwapchainImages(g_vr.swapchain[eye], count, &count,
                (XrSwapchainImageBaseHeader *) images), "xrEnumerateSwapchainImages"))
            return 0;
        g_vr.image_count[eye] = count;
        for (i = 0; i < count; ++i)
            g_vr.image_name[eye][i] = images[i].image;
    }

    g_vr.sc_width = width;
    g_vr.sc_height = height;
    vr_gl_disable_srgb_write();
    DebugMessage(M64MSG_INFO, "VR: swapchains %ux%u per eye, %u images, format 0x%04x%s",
                 width, height, g_vr.image_count[0], (unsigned int) g_vr.sc_format, g_vr.sc_srgb ? " (sRGB)" : "");
    return 1;
}

static void vr_destroy_session(void)
{
    int eye;

    vr_input_session_end();
    for (eye = 0; eye < 2; ++eye) {
        if (g_vr.swapchain[eye] != XR_NULL_HANDLE)
            g_xr.DestroySwapchain(g_vr.swapchain[eye]);
        g_vr.swapchain[eye] = XR_NULL_HANDLE;
        g_vr.image_count[eye] = 0;
        g_vr.acquired[eye] = 0;
        g_vr.released_once[eye] = 0;
        g_vr.stand_in_released[eye] = 0;
    }
    if (g_vr.local_space != XR_NULL_HANDLE)
        g_xr.DestroySpace(g_vr.local_space);
    g_vr.local_space = XR_NULL_HANDLE;
    if (g_vr.session != XR_NULL_HANDLE)
        g_xr.DestroySession(g_vr.session);
    g_vr.session = XR_NULL_HANDLE;

    g_vr.session_state = XR_SESSION_STATE_UNKNOWN;
    g_vr.session_running = 0;
    g_vr.lost = 0;
    g_vr.frame_begun = 0;
    g_vr.have_last_submit = 0;
    g_vr.picture_new = 0;
    g_vr.last_wait_host_ns = 0;
    g_vr.cadence_ns = 0;
    g_vr.wait_margin_ns = 0;
}

/* ----------------------------------------------------------------- events */

static void vr_end_frame(const m64p_vr_submit *submit);

static void vr_session_state_changed(XrSessionState state)
{
    DebugMessage(M64MSG_INFO, "VR: session %s", vr_state_name(state));
    g_vr.session_state = state;

    switch (state) {
    case XR_SESSION_STATE_READY: {
        XrSessionBeginInfo begin_info;
        memset(&begin_info, 0, sizeof(begin_info));
        begin_info.type = XR_TYPE_SESSION_BEGIN_INFO;
        begin_info.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        if (vr_xr_check(g_xr.BeginSession(g_vr.session, &begin_info), "xrBeginSession"))
            g_vr.session_running = 1;
        break;
    }
    case XR_SESSION_STATE_STOPPING:
        if (g_vr.frame_begun)
            vr_end_frame(NULL);
        vr_xr_check(g_xr.EndSession(g_vr.session), "xrEndSession");
        g_vr.session_running = 0;
        break;
    case XR_SESSION_STATE_LOSS_PENDING:
    case XR_SESSION_STATE_EXITING:
        g_vr.lost = 1;
        break;
    default:
        break;
    }
}

static void vr_poll_events(void)
{
    XrEventDataBuffer event;

    for (;;) {
        memset(&event, 0, sizeof(event));
        event.type = XR_TYPE_EVENT_DATA_BUFFER;
        if (g_xr.PollEvent(g_vr.instance, &event) != XR_SUCCESS)
            break;

        switch (event.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            const XrEventDataSessionStateChanged *changed = (const XrEventDataSessionStateChanged *) &event;
            if (changed->session == g_vr.session && g_vr.session != XR_NULL_HANDLE)
                vr_session_state_changed(changed->state);
            break;
        }
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
            DebugMessage(M64MSG_WARNING, "VR: the OpenXR runtime is going away");
            g_vr.lost = 1;
            break;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
            const XrEventDataReferenceSpaceChangePending *change = (const XrEventDataReferenceSpaceChangePending *) &event;
            if (change->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                g_vr.recenter_requested = 1;  /* the runtime recentred: take the new pose as home */
            break;
        }
        case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
            vr_input_profile_changed();
            break;
        case XR_TYPE_EVENT_DATA_EVENTS_LOST:
            DebugMessage(M64MSG_WARNING, "VR: OpenXR events were lost");
            break;
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------- frame loop */

static void vr_locate_views(XrTime display_time)
{
    XrViewLocateInfo locate_info;
    XrViewState view_state;
    XrView views[2];
    uint32_t count = 0;

    memset(&locate_info, 0, sizeof(locate_info));
    locate_info.type = XR_TYPE_VIEW_LOCATE_INFO;
    locate_info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locate_info.displayTime = display_time;
    locate_info.space = g_vr.local_space;
    memset(&view_state, 0, sizeof(view_state));
    view_state.type = XR_TYPE_VIEW_STATE;
    memset(views, 0, sizeof(views));
    views[0].type = views[1].type = XR_TYPE_VIEW;

    if (!vr_xr_check(g_xr.LocateViews(g_vr.session, &locate_info, &view_state, 2, &count, views), "xrLocateViews")
        || count != 2)
        return;

    vr_views_update(views, view_state.viewStateFlags);
    g_vr.frame.frame_id++;
    vr_agent_views_located();
}

static int vr_wait_begin_frame(void)
{
    XrFrameWaitInfo wait_info;
    XrFrameState frame_state;
    XrFrameBeginInfo begin_info;
    XrResult result;

    memset(&wait_info, 0, sizeof(wait_info));
    wait_info.type = XR_TYPE_FRAME_WAIT_INFO;
    memset(&frame_state, 0, sizeof(frame_state));
    frame_state.type = XR_TYPE_FRAME_STATE;
    if (!vr_xr_check(g_xr.WaitFrame(g_vr.session, &wait_info, &frame_state), "xrWaitFrame"))
        return 0;
    g_vr.last_wait_host_ns = vr_host_time_ns();

    memset(&begin_info, 0, sizeof(begin_info));
    begin_info.type = XR_TYPE_FRAME_BEGIN_INFO;
    result = g_xr.BeginFrame(g_vr.session, &begin_info);  /* XR_FRAME_DISCARDED is a success code */
    if (!vr_xr_check(result, "xrBeginFrame"))
        return 0;

    g_vr.frame_begun = 1;
    g_vr.frame_state = frame_state;
    /* pictures drawn from these views are shown by the next frame */
    g_vr.frame.display_time = frame_state.predictedDisplayTime + frame_state.predictedDisplayPeriod;
    g_vr.frame.display_period = frame_state.predictedDisplayPeriod;
    if (frame_state.shouldRender)
        vr_locate_views(g_vr.frame.display_time);
    return 1;
}

static XrSwapchainSubImage vr_sub_image(int eye, const m64p_vr_rect *rect)
{
    XrSwapchainSubImage sub;
    int32_t x = rect->x < 0 ? 0 : rect->x;
    int32_t y = rect->y < 0 ? 0 : rect->y;
    int32_t w = rect->width, h = rect->height;

    if (x > (int32_t) g_vr.sc_width - 1) x = (int32_t) g_vr.sc_width - 1;
    if (y > (int32_t) g_vr.sc_height - 1) y = (int32_t) g_vr.sc_height - 1;
    if (w <= 0 || x + w > (int32_t) g_vr.sc_width) w = (int32_t) g_vr.sc_width - x;
    if (h <= 0 || y + h > (int32_t) g_vr.sc_height) h = (int32_t) g_vr.sc_height - y;

    memset(&sub, 0, sizeof(sub));
    sub.swapchain = g_vr.swapchain[eye];
    sub.imageRect.offset.x = x;
    sub.imageRect.offset.y = y;
    sub.imageRect.extent.width = w;
    sub.imageRect.extent.height = h;
    sub.imageArrayIndex = 0;
    return sub;
}

static XrCompositionLayerQuad vr_screen_quad(int eye, XrEyeVisibility visibility, const m64p_vr_submit *submit)
{
    XrCompositionLayerQuad quad;
    const float aspect = submit->quad_aspect > 0.01f ? submit->quad_aspect : 4.0f / 3.0f;

    memset(&quad, 0, sizeof(quad));
    quad.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
    quad.space = g_vr.local_space;
    quad.eyeVisibility = visibility;
    quad.subImage = vr_sub_image(eye, &submit->rect[eye]);
    quad.pose = vr_screen_pose();
    quad.size.height = g_vr.cfg.screen_height;
    quad.size.width = g_vr.cfg.screen_height * aspect;
    return quad;
}

int vr_eye_stand_in_ready(int eye)
{
    XrSwapchainImageAcquireInfo acquire_info;
    XrSwapchainImageWaitInfo wait_info;
    XrSwapchainImageReleaseInfo release_info;
    uint32_t index = 0;

    if (eye < 0 || eye > 1)
        return 0;
    if (g_vr.released_once[eye] || g_vr.stand_in_released[eye])
        return 1;
    if (g_vr.sim || g_vr.swapchain[eye] == XR_NULL_HANDLE || g_vr.acquired[eye])
        return 0;

    memset(&acquire_info, 0, sizeof(acquire_info));
    acquire_info.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    if (!vr_xr_check(g_xr.AcquireSwapchainImage(g_vr.swapchain[eye], &acquire_info, &index),
                     "xrAcquireSwapchainImage (stand-in)"))
        return 0;
    memset(&wait_info, 0, sizeof(wait_info));
    wait_info.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wait_info.timeout = XR_INFINITE_DURATION;
    vr_xr_check(g_xr.WaitSwapchainImage(g_vr.swapchain[eye], &wait_info), "xrWaitSwapchainImage (stand-in)");
    memset(&release_info, 0, sizeof(release_info));
    release_info.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
    if (!vr_xr_check(g_xr.ReleaseSwapchainImage(g_vr.swapchain[eye], &release_info), "xrReleaseSwapchainImage (stand-in)"))
        return 0;
    g_vr.stand_in_released[eye] = 1;
    return 1;
}

/* SteamVR keeps, for each quad layer's place among a frame's quads (the
 * first, the second...), the textures it made for the swapchain that used
 * that place first in the session, and shows no other swapchain's images
 * there: the menu's panel, in the place where the flat screen had been,
 * showed the screen's last picture. So each place always gets the same
 * swapchain: the first two the eyes' (the flat screen's quads), then the
 * menu's panel or toast, then its beams and ring; when the menu shows without
 * the flat screen's two quads, stand-ins hold their places (vr_menu_layers). */
static void vr_end_frame(const m64p_vr_submit *submit)
{
    XrCompositionLayerProjectionView projection_views[2];
    XrCompositionLayerProjection projection;
    XrCompositionLayerQuad quads[2];
    const XrCompositionLayerBaseHeader *layers[8];
    uint32_t layer_count = 0, screen_quads = 0;
    XrFrameEndInfo end_info;
    XrResult result;
    int eye;

    if (!g_vr.frame_begun)
        return;

    if (submit != NULL && g_vr.frame_state.shouldRender) {
        switch (submit->layer) {
        case M64VR_LAYER_PROJECTION:
            if (!g_vr.released_once[0] || !g_vr.released_once[1])
                break;
            memset(projection_views, 0, sizeof(projection_views));
            for (eye = 0; eye < 2; ++eye) {
                const m64p_vr_view *view = &submit->view[eye];
                projection_views[eye].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                projection_views[eye].pose.orientation.x = view->pose.qx;
                projection_views[eye].pose.orientation.y = view->pose.qy;
                projection_views[eye].pose.orientation.z = view->pose.qz;
                projection_views[eye].pose.orientation.w = view->pose.qw;
                projection_views[eye].pose.position.x = view->pose.px;
                projection_views[eye].pose.position.y = view->pose.py;
                projection_views[eye].pose.position.z = view->pose.pz;
                projection_views[eye].fov.angleLeft = view->fov.left;
                projection_views[eye].fov.angleRight = view->fov.right;
                projection_views[eye].fov.angleUp = view->fov.up;
                projection_views[eye].fov.angleDown = view->fov.down;
                projection_views[eye].subImage = vr_sub_image(eye, &submit->rect[eye]);
            }
            memset(&projection, 0, sizeof(projection));
            projection.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
            projection.space = g_vr.local_space;
            projection.viewCount = 2;
            projection.views = projection_views;
            layers[layer_count++] = (const XrCompositionLayerBaseHeader *) &projection;
            break;
        case M64VR_LAYER_QUAD_STEREO:
            if (g_vr.released_once[0] && g_vr.released_once[1]) {
                quads[0] = vr_screen_quad(0, XR_EYE_VISIBILITY_LEFT, submit);
                quads[1] = vr_screen_quad(1, XR_EYE_VISIBILITY_RIGHT, submit);
                layers[layer_count++] = (const XrCompositionLayerBaseHeader *) &quads[0];
                layers[layer_count++] = (const XrCompositionLayerBaseHeader *) &quads[1];
                screen_quads = 2;
                break;
            }
            /* fall through: only eye 0 holds a picture */
        case M64VR_LAYER_QUAD_MONO:
            if (!g_vr.released_once[0])
                break;
            quads[0] = vr_screen_quad(0, XR_EYE_VISIBILITY_BOTH, submit);
            layers[layer_count++] = (const XrCompositionLayerBaseHeader *) &quads[0];
            screen_quads = 1;
            break;
        case M64VR_LAYER_NONE:
        default:
            break;
        }
    }
    /* the frontend's menu over the game */
    if (g_vr.frame_state.shouldRender)
        layer_count += vr_menu_layers(layers + layer_count, (uint32_t) (sizeof(layers) / sizeof(layers[0])) - layer_count,
                                      screen_quads);

    memset(&end_info, 0, sizeof(end_info));
    end_info.type = XR_TYPE_FRAME_END_INFO;
    end_info.displayTime = g_vr.frame_state.predictedDisplayTime;
    end_info.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end_info.layerCount = layer_count;
    end_info.layers = layer_count > 0 ? layers : NULL;
    result = g_xr.EndFrame(g_vr.session, &end_info);
    g_vr.frame_begun = 0;
    g_vr.frames_ended++;

    if (XR_FAILED(result) && l_EndFrameErrors < 10) {
        ++l_EndFrameErrors;
        vr_xr_check(result, "xrEndFrame");
    }
    if (g_vr.frames_ended % 3600 == 0) {
        DebugMessage(M64MSG_VERBOSE, "VR: %llu frames, %llu repeated without a new picture",
                     (unsigned long long) g_vr.frames_ended, (unsigned long long) g_vr.frames_repeated);
    }
}

/* ------------------------------------------------------------- scheduling */

/* xrWaitFrame is called at least this long before it is expected to return */
#define VR_WAIT_MARGIN_NS 2000000LL

static int64_t vr_wait_margin_ns(void)
{
    return g_vr.wait_margin_ns > 0 ? g_vr.wait_margin_ns : VR_WAIT_MARGIN_NS;
}

static int64_t vr_display_period_ns(void)
{
    return g_vr.frame_state.predictedDisplayPeriod > 0 ? (int64_t) g_vr.frame_state.predictedDisplayPeriod : 11111111LL;
}

/* The frame loop runs: a running session, or the simulated headset */
static int vr_cycling(void)
{
    if (g_vr.sim)
        return 1;
    return g_vr.session != XR_NULL_HANDLE && g_vr.session_running && !g_vr.lost;
}

/* Host time from which the next frame is waited for */
static int64_t vr_cycle_due_ns(void)
{
    if (g_vr.last_wait_host_ns == 0)
        return 0;
    return g_vr.last_wait_host_ns + (g_vr.cadence_ns > 0 ? g_vr.cadence_ns : vr_display_period_ns()) - vr_wait_margin_ns();
}

/* The runtime's cadence, learnt from xrWaitFrame. When it blocked, the runtime
 * set the pace and the time between returns is its cadence (a throttling
 * runtime returns every other display period); when it returned at once, the
 * frame was late and the cadence is shorter than assumed.
 *
 * And how early to call it. A call that returned at once although it was
 * made when due came after the runtime's wake-up point: SteamVR then returns
 * the next display time it can still make and takes the frame for a late one,
 * and enough late frames have it throttle the application to half or a
 * quarter of the display rate. The next return is as late, so the margin
 * grows until calls block a little; one that blocked long held emulation for
 * nothing, and the margin shrinks, as it does when the call returned the
 * display time of the previous frame again (too early for a runtime that does
 * not block). A call the emulation made late tells nothing. */
static void vr_note_wait(int64_t called_ns, int64_t previous_ns, int64_t due_ns, int display_advanced)
{
    const int64_t period = vr_display_period_ns();
    const int64_t returned_ns = g_vr.last_wait_host_ns;
    const int64_t blocked = returned_ns - called_ns;
    int64_t cadence = g_vr.cadence_ns > 0 ? g_vr.cadence_ns : period;
    int64_t margin = vr_wait_margin_ns();

    if (blocked > 500000 && previous_ns > 0) {
        const int64_t interval = returned_ns - previous_ns;
        if (interval > period / 2 && interval < 4 * period)
            cadence += (interval - cadence) / 4;
    } else {
        cadence = (cadence + period) / 2;
    }
    g_vr.cadence_ns = cadence < period ? period : cadence;

    if (!display_advanced)
        margin -= 1000000;
    else if (previous_ns > 0 && called_ns <= due_ns + 1000000) {
        if (blocked < 500000)
            margin += 1000000;
        else if (blocked > 3000000)
            margin -= 500000;
    }
    if (margin > g_vr.cadence_ns * 3 / 4)
        margin = g_vr.cadence_ns * 3 / 4;
    g_vr.wait_margin_ns = margin < VR_WAIT_MARGIN_NS ? VR_WAIT_MARGIN_NS : margin;
}

static void vr_log_stats(int64_t now)
{
    double seconds;
    int64_t last_end, pace_exit, picture_start;

    if (l_stats.start_ns == 0) {
        l_stats.start_ns = now;
        return;
    }
    if (now - l_stats.start_ns < VR_STATS_PERIOD_NS)
        return;
    seconds = (double) (now - l_stats.start_ns) / 1e9;
    DebugMessage(M64MSG_INFO, "VR: %.1f headset frames/s (runtime every %.1f ms), %.1f new pictures/s, %.1f VI/s; "
                 "longest gap between frames %.1f ms, xrWaitFrame held emulation %.1f ms/s",
                 (double) l_stats.frames / seconds, (double) g_vr.cadence_ns / 1e6, (double) l_stats.pictures / seconds,
                 (double) l_stats.vis / seconds, (double) l_stats.longest_gap_ns / 1e6, (double) l_stats.held_ns / 1e6 / seconds);
    DebugMessage(M64MSG_INFO, "VR: display period %.1f ms; xrWaitFrame called %.1f ms early, blocked %.1f ms on average, %.0f%% returned at once; "
                 "display time steps of 1/2/3/4+ periods: %llu/%llu/%llu/%llu; frames open %.1f ms on average, %.1f at most, "
                 "%llu over a period; xrEndFrame %.2f ms on average, %.1f at most; swapchain image waits %.2f ms on average, "
                 "%.1f at most; pictures %.1f ms from VR_GetFrame to VR_Submit on average, %.1f at most; "
                 "emulation busy %.0f%% of the time, %.1f ms at most between sleeps",
                 (double) vr_display_period_ns() / 1e6, (double) vr_wait_margin_ns() / 1e6,
                 l_stats.waits ? (double) l_stats.blocked_ns / 1e6 / (double) l_stats.waits : 0.0,
                 l_stats.waits ? 100.0 * (double) l_stats.waits_at_once / (double) l_stats.waits : 0.0,
                 (unsigned long long) l_stats.steps[1], (unsigned long long) l_stats.steps[2],
                 (unsigned long long) l_stats.steps[3], (unsigned long long) l_stats.steps[4],
                 l_stats.frames ? (double) l_stats.open_ns / 1e6 / (double) l_stats.frames : 0.0,
                 (double) l_stats.open_max_ns / 1e6, (unsigned long long) l_stats.open_late,
                 l_stats.frames ? (double) l_stats.end_ns / 1e6 / (double) l_stats.frames : 0.0,
                 (double) l_stats.end_max_ns / 1e6,
                 l_stats.images ? (double) l_stats.image_ns / 1e6 / (double) l_stats.images : 0.0,
                 (double) l_stats.image_max_ns / 1e6,
                 l_stats.pictures ? (double) l_stats.picture_ns / 1e6 / (double) l_stats.pictures : 0.0,
                 (double) l_stats.picture_max_ns / 1e6,
                 100.0 * (double) l_stats.busy_ns / (double) (now - l_stats.start_ns), (double) l_stats.busy_max_ns / 1e6);
    last_end = l_stats.last_end_ns;
    pace_exit = l_stats.pace_exit_ns;
    picture_start = l_stats.picture_start_ns;
    memset(&l_stats, 0, sizeof(l_stats));
    l_stats.start_ns = now;
    l_stats.last_end_ns = last_end;
    l_stats.pace_exit_ns = pace_exit;
    l_stats.picture_start_ns = picture_start;
}

static void vr_cycle_end(const m64p_vr_submit *submit)
{
    int64_t now = vr_host_time_ns();

    if (g_vr.last_wait_host_ns > 0) {
        const int64_t open = now - g_vr.last_wait_host_ns;
        l_stats.open_ns += open;
        if (open > l_stats.open_max_ns)
            l_stats.open_max_ns = open;
        if (open > vr_display_period_ns())
            l_stats.open_late++;
    }
    if (g_vr.sim)
        vr_sim_end_frame();
    else
        vr_end_frame(submit);
    {
        const int64_t ended = vr_host_time_ns();
        l_stats.end_ns += ended - now;
        if (ended - now > l_stats.end_max_ns)
            l_stats.end_max_ns = ended - now;
        now = ended;
    }
    l_stats.frames++;
    if (l_stats.last_end_ns > 0 && now - l_stats.last_end_ns > l_stats.longest_gap_ns)
        l_stats.longest_gap_ns = now - l_stats.last_end_ns;
    l_stats.last_end_ns = now;
}

static int vr_cycle_begin(int64_t due_ns)
{
    const int64_t called = vr_host_time_ns();
    const int64_t previous = g_vr.last_wait_host_ns;
    const XrTime previous_display = g_vr.frame_state.predictedDisplayTime;
    const int begun = g_vr.sim ? vr_sim_wait_begin() : vr_wait_begin_frame();

    if (g_vr.last_wait_host_ns == previous) {
        g_vr.last_wait_host_ns = vr_host_time_ns();  /* xrWaitFrame failed: try again a period later */
    } else {
        const int64_t blocked = g_vr.last_wait_host_ns - called;
        const int64_t period = vr_display_period_ns();
        l_stats.waits++;
        l_stats.blocked_ns += blocked > 0 ? blocked : 0;
        if (blocked < 500000)
            l_stats.waits_at_once++;
        if (previous_display > 0 && g_vr.frame_state.predictedDisplayTime > previous_display) {
            const int64_t steps = ((int64_t) (g_vr.frame_state.predictedDisplayTime - previous_display) + period / 2) / period;
            l_stats.steps[steps >= 4 ? 4 : steps >= 1 ? steps : 0]++;
        }
        vr_note_wait(called, previous, due_ns,
                     previous_display == 0 || g_vr.frame_state.predictedDisplayTime > previous_display);
    }
    return begun;
}

/* Cycles a frame if one is due within _slack_ns. Returns how long xrWaitFrame
 * blocked. */
static int64_t vr_service(int64_t slack_ns)
{
    int64_t now, due;

    if (!g_vr.sim) {
        if (g_vr.session == XR_NULL_HANDLE)
            return 0;
        vr_poll_events();
    }
    if (!vr_cycling())
        return 0;
    now = vr_host_time_ns();
    vr_log_stats(now);
    due = vr_cycle_due_ns();
    if (now + slack_ns < due)
        return 0;

    now = vr_host_time_ns();
    if (!vr_cycle_begin(due))
        return 0;
    /* the frontend's menu: its input, drawing and layers */
    vr_menu_frame();
    /* ended at once, with the newest pictures (see the top of the file) */
    if (!g_vr.picture_new)
        g_vr.frames_repeated++;
    g_vr.picture_new = 0;
    vr_cycle_end(g_vr.have_last_submit ? &g_vr.last_submit : NULL);
    return g_vr.last_wait_host_ns > now ? g_vr.last_wait_host_ns - now : 0;
}

void vr_frame_tick(int speed_limited)
{
    int64_t now;

    if (!g_vr.sim && g_vr.session == XR_NULL_HANDLE)
        return;
    /* The frontend may change settings while the game runs: read them again
     * once a second. Not while paused (vr_idle_frame), when a frontend's
     * settings dialog may be writing them. */
    now = vr_host_time_ns();
    if (now >= l_next_config_ns) {
        static const char *const tracking[] = { "6DoF", "3DoF", "no" };
        l_next_config_ns = now + 1000000000LL;
        if (vr_config_reload_live(&g_vr.cfg))
            DebugMessage(M64MSG_INFO, "VR: settings changed: %s tracking, %.4g units/m, camera up %.2f m and forward %.2f m, "
                         "screen %.2f m tall at %.2f m, rumble %.0f%%",
                         tracking[g_vr.cfg.tracking_mode], g_vr.cfg.units_per_meter, g_vr.cfg.camera_height,
                         g_vr.cfg.camera_forward, g_vr.cfg.screen_height, g_vr.cfg.screen_distance,
                         g_vr.cfg.controller_rumble * 100.0f);
    }
    l_stats.vis++;
    /* Without the speed limiter (fast forward), only once the frame is due,
     * so that xrWaitFrame does not hold emulation at all */
    l_stats.held_ns += vr_service(speed_limited ? 0 : -vr_wait_margin_ns());
}

int vr_pace_ms(double ms)
{
    int64_t now, deadline;

    if (!g_vr.sim && g_vr.session == XR_NULL_HANDLE)
        return 0;
    now = vr_host_time_ns();
    if (l_stats.pace_exit_ns > 0) {
        const int64_t busy = now - l_stats.pace_exit_ns;
        l_stats.busy_ns += busy;
        if (busy > l_stats.busy_max_ns)
            l_stats.busy_max_ns = busy;
    }
    deadline = now + (int64_t) (ms * 1e6);
    for (;;) {
        int64_t wake = deadline;

        vr_service(1000000);
        now = vr_host_time_ns();
        if (now >= deadline)
            break;
        if (vr_cycling() && vr_cycle_due_ns() < wake)
            wake = vr_cycle_due_ns();
        if (wake - now >= 1000000)
            vr_sleep_ms((unsigned int) ((wake - now) / 1000000));
        else if (wake == deadline)
            break;
        /* else the frame is due within a millisecond: the next vr_service waits for it */
    }
    l_stats.pace_exit_ns = vr_host_time_ns();
    return 1;
}

int vr_idle_frame(void)
{
    if (!g_vr.sim && g_vr.session == XR_NULL_HANDLE)
        return 0;
    vr_input_idle();
    return vr_pace_ms(10.0);
}

void vr_on_video_quit(void)
{
    if (g_vr.session != XR_NULL_HANDLE || g_vr.sim) {
        DebugMessage(M64MSG_WARNING, "VR: the video plugin closed its window without VR_Shutdown");
        VR_Shutdown();
    }
}

void vr_core_shutdown(void)
{
    /* No graphics context is current here; the plugin should have ended the
     * session. Destroying the instance releases whatever is left. */
    g_vr.session = XR_NULL_HANDLE;
    g_vr.local_space = XR_NULL_HANDLE;
    g_vr.swapchain[0] = g_vr.swapchain[1] = XR_NULL_HANDLE;
    vr_destroy_instance();
    vr_unload_loader();
    memset(&g_vr, 0, sizeof(g_vr));
}

/* ---------------------------------------------------------------- exports */

EXPORT int CALL VR_IsEnabled(void)
{
    return vr_is_enabled();
}

EXPORT m64p_error CALL VR_Init(m64p_vr_gfx_api api, const void *binding, m64p_vr_swapchain_info *info)
{
    if (info == NULL || info->size < sizeof(m64p_vr_swapchain_info))
        return M64ERR_INPUT_ASSERT;
    if (g_vr.session != XR_NULL_HANDLE || g_vr.sim)
        return M64ERR_ALREADY_INIT;

    vr_config_load(&g_vr.cfg);
    if (!g_vr.cfg.enabled)
        return M64ERR_INVALID_STATE;
    if (api != M64VR_GFX_OPENGL)
        return M64ERR_UNSUPPORTED;

    memset(&l_stats, 0, sizeof(l_stats));
    g_vr.last_wait_host_ns = 0;
    g_vr.cadence_ns = 0;
    g_vr.wait_margin_ns = 0;
    if (vr_sim_requested()) {
        g_vr.frame_begun = 0;
        g_vr.have_last_submit = 0;
        g_vr.picture_new = 0;
        g_vr.frames_ended = 0;
        g_vr.frames_repeated = 0;
        g_vr.recenter_requested = 0;
        g_vr.acquired[0] = g_vr.acquired[1] = 0;
        g_vr.released_once[0] = g_vr.released_once[1] = 0;
        g_vr.stand_in_released[0] = g_vr.stand_in_released[1] = 0;
        if (vr_sim_init(info) != M64ERR_SUCCESS)
            return M64ERR_SYSTEM_FAIL;
        vr_input_session_begin();
        vr_agent_session_begin();
        vr_menu_session_begin();
        return M64ERR_SUCCESS;
    }

    if (!vr_create_instance())
        return M64ERR_SYSTEM_FAIL;
    if (!vr_get_system() || !vr_create_session(api, binding) || !vr_create_swapchains()) {
        vr_destroy_session();
        vr_destroy_instance();
        return M64ERR_SYSTEM_FAIL;
    }

    vr_views_reset();
    g_vr.frame_begun = 0;
    g_vr.have_last_submit = 0;
    g_vr.picture_new = 0;
    g_vr.frames_ended = 0;
    g_vr.frames_repeated = 0;
    g_vr.recenter_requested = 0;
    l_EndFrameErrors = 0;

    info->width = g_vr.sc_width;
    info->height = g_vr.sc_height;
    info->format = g_vr.sc_format;
    info->is_srgb = (uint32_t) g_vr.sc_srgb;

    vr_input_session_begin();
    vr_agent_session_begin();
    vr_menu_session_begin();
    vr_poll_events();  /* usually IDLE then READY: the session begins right away */
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_Shutdown(void)
{
    int i;

    if (g_vr.sim) {
        vr_menu_session_end();
        vr_input_session_end();
        vr_agent_session_end();
        vr_sim_shutdown();
        return M64ERR_SUCCESS;
    }
    if (g_vr.session == XR_NULL_HANDLE)
        return M64ERR_NOT_INIT;
    vr_menu_session_end();
    vr_agent_session_end();

    if (g_vr.frame_begun)
        vr_end_frame(NULL);

    if (g_vr.session_running && !g_vr.lost) {
        vr_xr_check(g_xr.RequestExitSession(g_vr.session), "xrRequestExitSession");
        /* Keep the frame loop going until the runtime says STOPPING. */
        for (i = 0; i < 200 && g_vr.session_running; ++i) {
            vr_poll_events();
            if (!g_vr.session_running)
                break;
            if (vr_wait_begin_frame())
                vr_end_frame(NULL);
            else
                vr_sleep_ms(5);
        }
    }

    DebugMessage(M64MSG_INFO, "VR: session closed after %llu frames (%llu repeated without a new picture)",
                 (unsigned long long) g_vr.frames_ended, (unsigned long long) g_vr.frames_repeated);
    vr_destroy_session();
    /* The instance goes with the session, as in DolphinXR: once a session has
     * exited, SteamVR keeps its home in front of a new session of the same
     * instance (FOCUSED, frames accepted, none shown). The next VR_Init starts
     * like a new application. */
    vr_destroy_instance();
    return M64ERR_SUCCESS;
}

EXPORT m64p_vr_state CALL VR_GetState(void)
{
    if (g_vr.sim)
        return M64VR_STATE_FOCUSED;
    if (g_vr.session == XR_NULL_HANDLE)
        return vr_is_enabled() ? M64VR_STATE_UNAVAILABLE : M64VR_STATE_DISABLED;
    if (g_vr.lost)
        return M64VR_STATE_LOST;
    if (!g_vr.session_running)
        return M64VR_STATE_IDLE;
    switch (g_vr.session_state) {
    case XR_SESSION_STATE_FOCUSED: return M64VR_STATE_FOCUSED;
    case XR_SESSION_STATE_VISIBLE: return M64VR_STATE_VISIBLE;
    default: return M64VR_STATE_RUNNING;
    }
}

EXPORT m64p_error CALL VR_GetFrame(m64p_vr_frame *frame)
{
    if (frame == NULL || frame->size < sizeof(m64p_vr_frame))
        return M64ERR_INPUT_ASSERT;
    if (g_vr.session == XR_NULL_HANDLE && !g_vr.sim)
        return M64ERR_INVALID_STATE;

    if (l_stats.picture_start_ns == 0)
        l_stats.picture_start_ns = vr_host_time_ns();
    *frame = g_vr.frame;
    frame->size = sizeof(m64p_vr_frame);
    if (g_vr.sim || g_vr.frame_state.shouldRender)
        frame->flags |= M64VR_FRAME_SHOULD_RENDER;
    else
        frame->flags &= ~M64VR_FRAME_SHOULD_RENDER;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_AcquireImage(int eye, uint64_t *image)
{
    XrSwapchainImageAcquireInfo acquire_info;
    XrSwapchainImageWaitInfo wait_info;
    uint32_t index = 0;

    if (eye < 0 || eye > 1 || image == NULL)
        return M64ERR_INPUT_ASSERT;
    if (g_vr.sim)
        return vr_sim_acquire(eye, image);
    if (g_vr.session == XR_NULL_HANDLE || g_vr.swapchain[eye] == XR_NULL_HANDLE)
        return M64ERR_INVALID_STATE;

    if (!g_vr.acquired[eye]) {
        const int64_t start = vr_host_time_ns();
        int64_t waited;
        memset(&acquire_info, 0, sizeof(acquire_info));
        acquire_info.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
        if (!vr_xr_check(g_xr.AcquireSwapchainImage(g_vr.swapchain[eye], &acquire_info, &index), "xrAcquireSwapchainImage"))
            return M64ERR_SYSTEM_FAIL;
        memset(&wait_info, 0, sizeof(wait_info));
        wait_info.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
        wait_info.timeout = XR_INFINITE_DURATION;
        if (!vr_xr_check(g_xr.WaitSwapchainImage(g_vr.swapchain[eye], &wait_info), "xrWaitSwapchainImage"))
            return M64ERR_SYSTEM_FAIL;
        g_vr.acquired[eye] = 1;
        g_vr.acquired_index[eye] = index;
        waited = vr_host_time_ns() - start;
        l_stats.image_ns += waited;
        l_stats.images++;
        if (waited > l_stats.image_max_ns)
            l_stats.image_max_ns = waited;
    }

    *image = g_vr.image_name[eye][g_vr.acquired_index[eye]];
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_ReleaseImage(int eye)
{
    XrSwapchainImageReleaseInfo release_info;

    if (eye < 0 || eye > 1)
        return M64ERR_INPUT_ASSERT;
    if (g_vr.sim)
        return vr_sim_release(eye);
    if (g_vr.session == XR_NULL_HANDLE || !g_vr.acquired[eye])
        return M64ERR_INVALID_STATE;

    vr_agent_released(eye, g_vr.image_name[eye][g_vr.acquired_index[eye]]);
    vr_gl_flush();
    memset(&release_info, 0, sizeof(release_info));
    release_info.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
    g_vr.acquired[eye] = 0;
    if (!vr_xr_check(g_xr.ReleaseSwapchainImage(g_vr.swapchain[eye], &release_info), "xrReleaseSwapchainImage"))
        return M64ERR_SYSTEM_FAIL;
    g_vr.released_once[eye] = 1;
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_Submit(const m64p_vr_submit *submit)
{
    if (submit == NULL || submit->size < sizeof(m64p_vr_submit))
        return M64ERR_INPUT_ASSERT;
    if (g_vr.sim)
        vr_sim_submit(submit);  /* counts and dumps */
    else if (g_vr.session == XR_NULL_HANDLE)
        return M64ERR_INVALID_STATE;

    g_vr.last_submit = *submit;
    g_vr.last_submit.size = sizeof(m64p_vr_submit);
    g_vr.have_last_submit = 1;
    l_stats.pictures++;
    if (l_stats.picture_start_ns > 0) {
        const int64_t picture = vr_host_time_ns() - l_stats.picture_start_ns;
        l_stats.picture_ns += picture;
        if (picture > l_stats.picture_max_ns)
            l_stats.picture_max_ns = picture;
        l_stats.picture_start_ns = 0;
    }
    g_vr.picture_new = 1;
    vr_agent_submitted(submit);
    /* the next frame shows it */
    return M64ERR_SUCCESS;
}

EXPORT m64p_error CALL VR_Recenter(void)
{
    g_vr.recenter_requested = 1;
    return M64ERR_SUCCESS;
}
