# The VR menu and the VR Elements window

Choosing how a game's 2D elements show in the headset (its sky as a background, a HUD on the
screen, a sprite hidden) used to mean GLideN64's numpad picker, whose text is drawn into the eye
pictures and is hard to read in the headset. Two interfaces replace that text:

- **the VR menu** in the headset, a port of DolphinXR's ImGui VR menu: a panel used with the VR
  controllers' lasers;
- **the VR Elements window** on the desktop (System > VR Elements...).

Both show the same state, which GLideN64 keeps: the selection, the highlight and the rules. The
numpad keys still work on that selection.

Plan: `C:\Users\Christophe\.claude\plans\this-repertory-is-for-cached-gosling.md`.

- E1: the window, and GLideN64's `VRAgentApi.h` version 4 (elements, picker, point pick,
  thumbnails, game settings).
- **E2 (this version):** the menu in the headset.

## Using the menu

- **Left thumbstick click** opens and closes it. The **left menu button** also closes it, and so
  does Close at its top right. The numpad **`*`** opens it on the Elements tab.
- It opens 1.25 m in front of the head (the head's yaw only), 0.12 m below the eyes, 1.2 m wide
  and 0.9 m high. Recenter (at its top, or a recenter of the headset) places it in front of the
  head again.
- **Lasers:** each controller points with a beam. The **trigger** selects (with a short pulse),
  and so does **A** on the right controller. The **thumbstick** scrolls, up to 8 steps a second.
  The cursor follows the hand that selected last.
- **While it is open**, the VR controllers give the game nothing and their rumble is off. A
  gamepad still plays the game. The game keeps running. When it closes, the controllers play
  again at once, except the inputs held at that moment (the click or button that closed it, a
  finger resting on a trigger or grip): each one reaches the game again once it is released, so
  closing the menu never presses anything in the game.
- **The toast:** while the menu is closed, short notices show below the view for a few seconds.
  They come from GLideN64 (the numpad's background and world scale keys) and from RMG (the issue
  report's "Recording an issue", "Issue report saved"). While the menu is open, its footer shows
  them.

### The Elements tab

- **Pick on the game:** the right laser turns pink and ends in a ring at the virtual screen's
  distance. Point at the game, off the panel, and pull the trigger. The list then shows every
  element under that point, the top one first, so a sky behind the HUD is listed too. Select
  one, or go Back to the list.
- **The list:** the last frame's 2D elements with their thumbnails, kind, before or after the 3D,
  texture size and format, draws, and the placement (automatic, or "> Whole view" when a rule
  sets it). **3D elements** lists the 3D scene too. A row stays a few seconds after its element
  leaves the frame, greyed, so the list does not jump while sprites animate.
- **Highlight:** the selected element **blinks** in the headset, or is **hidden**, or is the
  **only** 2D element drawn.
- **The selected element:** a larger thumbnail and its details, then its placement in the
  headset: **Auto, Screen, Background, Backdrop, Whole view, Hidden**. **Rule matches** (texture
  and combiner, texture, or combiner) and **Depth** (any draw, depth compare on, off) choose which
  draws a new rule covers. `<< Previous` and `Next >>` step through the list.
- Every change is saved at once, in GLideN64's rules file for the game
  (`<config>/GLideN64-VR/<ROM name>.ini`), as with the numpad.

### The VR tab (this game's settings)

- **Background** (Black, Fill, Scale, Stretch, Sphere, Tile) and **Background size**, around a
  2D background.
- **World scale** (game units per metre; Default: the VR settings' value).
- **Mode** (the VR settings' mode, Auto, Screen, Immersive), **Camera height** and **Camera
  forward** (Default: the VR settings' values).
- They are saved in the game's section of the config (`[<ROM MD5>]`, the same keys as Settings >
  VR for the game) and apply within a second. GLideN64 saves the background and world scale. RMG
  writes the mode and camera, and saves the config file a second after the last change, so a
  slider being dragged does not write it each frame.
- With a test rules folder (`M64P_VR_RULES_DIR`), GLideN64 keeps the background and world scale
  in the test file's `[Game]` section. It reads the mode and camera from there only when the game
  starts, so the menu greys them out.

## The VR Elements window (E1)

System > VR Elements... (shown when the core has VR) opens a non-modal window with the same
model:

- the elements list with thumbnails, Show 3D elements, and the highlight;
- the selected element, with the same placement, match and depth controls;
- **Pick on Picture:** the left eye's picture; click a point to list the elements under it;
- this game's background, background size and world scale.

The window and the menu share `VR::ElementSelector`. It runs on the emulation thread and fetches
the elements and picker state about 10 times a second while either is open.

## How it works

- **GLideN64** knows the elements. `VRAgentApi.h` version 4 opens them to RMG: the last frame's
  elements with their rules, the picker state (selection, highlight, the *frontend* flag), rule
  changes saved at once, the game settings, thumbnails of cached textures, and the point pick.
  With the frontend flag set, GLideN64 draws no picker text or notices in the eyes. It hands its
  notices to RMG (a text and a serial), and the numpad `*` counts an open request.
- **The point pick:** during one picture, after each draw, GLideN64 copies the frame buffer
  pixel under the point into a small history texture (on the GPU), reads it back once, and lists
  the draws that changed it, the top one first. It costs a few milliseconds, where the issue
  report's draw map reads back after every draw.
- **The core** (`src/vr/vr_menu.c`) owns the OpenXR side:
  - the image RMG draws into, a texture of the core's, 1536 x 1080: the canvas (1440 x 1080), then
    the beams' 16 px strips and the pick's 64 px ring;
  - two swapchains made with the session, into which that image's parts are copied each headset
    frame (`glCopyImageSubData`, the bytes as they are): the panel's (the canvas; the toast is its
    top left) and the pointers' (the strips and the ring);
  - the controllers' aim poses and the left thumbstick click (`vr_input.c`), read once per
    headset frame in `vr_service`, so the menu also works while emulation is paused;
  - each laser met with the panel, turned into canvas pixels; select presses and releases
    counted, so that a short click is never lost; the thumbstick's scrolling;
  - the quad layers: the panel (source alpha), the beams (quads along each ray, turned to face
    the eyes), the pick's ring, or the toast in the view space. They are drawn at the headset's
    rate.
  - Each quad keeps its place among the frame's quads for the whole session. SteamVR keeps the
    textures it made for each place (the first quad, the second...) for the swapchain that used it
    first, and shows no other swapchain there. After a normal boot, the flat screen's quad (from
    the eyes' swapchain, during the title screen) had taken the first place. The panel, later in
    that place, showed the title screen's last picture, and flickered where both had used it.
    So the first two places are the flat screen's (the eyes' swapchains), the third the panel's or
    the toast's, and the rest the beams' and the ring's. When the flat screen does not show,
    stand-ins hold its places: 1 cm quads from the eyes' swapchains, 10 m behind the head. An eye
    the game has not drawn yet gets an empty image released by the core, so that a stand-in can
    name it.
  - The pick projects the tip of the pick beam into the left eye's last picture (u, v).
- **RMG** (`Source/RMG/VR/VRMenu.*`, `VRMenuWidgets.*`) draws the panel with its own ImGui context
  and `ImGui_ImplOpenGL3`. Its callback runs on the emulation thread with GLideN64's context
  current, before each headset frame ends, while the panel or the toast shows. It draws into the
  core's image through its own framebuffer, and logs the first two images after each opening (the
  texture, the framebuffer's status, GL errors, a pixel read back). The GL state ImGui does not restore (framebuffers,
  unpack state, colour mask, clear colour, scissor, sRGB) is saved and put back. The font is
  `Data/font.ttf` at 28 px; the style is DolphinXR's.

### The API (`api/m64p_vr.h`)

| Call | |
|---|---|
| `VR_MenuSetCallback(callback, context)` | the frontend's drawing callback (set while no game runs). It gets `m64p_vr_menu_frame`: open, the image to draw (or none), the hands' points, presses, releases and wheel, the picks; a last call with the event *session end* lets it free its GL objects |
| `VR_MenuSetOpen(open)` | opens (placed in front of the head) or closes the menu |
| `VR_MenuSetPick(armed)` | arms the laser pick (disarmed after one pick, or when the menu closes) |
| `VR_MenuShowToast(milliseconds)` | shows the toast, whose image the callback draws at the top left (960 x 144) |
| `VR_MenuPulse(hand, amplitude, milliseconds)` | a haptic pulse |

Image rows: the callback draws as on a GL screen (its first row in memory is the bottom one); the
positions in the frame are from the top left, in canvas pixels.

For tests, `api/m64p_agent.h` adds `Agent_SetVRAim` (aim poses, or a canvas point the hand points
at), the left thumbstick click in `Agent_SetVRHands` (button 8), `Agent_GetVRMenu` (the state)
and `Agent_ReadVRMenu` (the panel's image).

## The agent

- `vr_menu` (RMG's Agent Server): `state`, `open`, `close`, `toggle` (the left thumbstick click),
  `point` and `click` at a canvas pixel, `aim` (yaw and pitch, off the panel), `trigger`,
  `scroll`, `pick`, `release` (gives the tracked aim back), and `image` (the panel's last image,
  over grey). When neither the menu nor the toast shows, the image is the last one drawn.
- `python tools/vr/agent_check.py --menu` opens the menu and reads its image, clicks the Elements
  tab, scrolls, toggles with the left thumbstick, picks on the game above the panel, then closes
  the menu and gives the aim back. It changes no rule or setting.

## Checked (simulated headset, Super Mario 64)

- The panel image upright and readable, with thumbnails; the strips and ring beside the canvas.
- A row clicked with the laser selects it; Hidden written to the rules file at once, Auto
  removing it; Next >>; Highlight Hide it removes the Mario head icon from the HUD.
- A pick above the panel lists the 3D scene and the warped flat triangles under the point.
- VR tab: Background Fill applied and saved; Camera height +0.10 m and Default, and Mode Screen
  and back, read by GLideN64 within a second ("VR: game settings changed") and written to the
  config once.
- The eye pictures with the menu open and closed differ only where the game animates: the GL
  state is put back.
- With the menu open, a VR stick pushed forward does not move Mario (mean picture difference
  0.08); closed, it does (42.8).
- The toast shows "Recording an issue (up to 60 s)" for its 4 s and GLideN64's "VR background:
  Scale x1.00"; the numpad `*` (scripted) opens the menu on the Elements tab.
- Pacing with the menu open: at the simulated 240 Hz, over 99% of frames on the next period; a
  headset frame open 0.1 to 0.3 ms on average.

## Later, on request

The grab bar to move the panel; other tabs (emulation, savestates, statistics); a preview of the
element under a resting laser.
