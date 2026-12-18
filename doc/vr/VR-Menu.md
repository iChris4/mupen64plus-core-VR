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
- E2: the menu in the headset, with the Elements and VR tabs.
- E3: DolphinXR's Main, Controllers and Savestates tabs, and a mapping of the VR controllers
  chosen in the [VR] settings.
- **Graphics (this version):** DolphinXR's Graphics tab, with GLideN64's settings that apply while
  a game runs, and `VRAgentApi.h` version 5.

## Using the menu

- **Left thumbstick click** opens and closes it (the right one when Left-handed is on). The
  **left menu button** also closes it, and so does Close at its top right. The numpad **`*`**
  opens it on the Elements tab.
- **Tabs:** Main, VR, Graphics, Elements, Controllers, Savestates. It opens on the last one shown
  (Main at first).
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

### The Main tab

- The game's name, its ID and region from the ROM header, and Running or Paused.
- **Pause Emulation / Resume Emulation.**
- **Fast Forward:** turns RMG's speed limiter off, so the game runs as fast as it can, and on again
  with the next press. The button shows Off or On.
- **Take Screenshot:** RMG's screenshot; the footer says "Screenshot saved".
- **Reset:** a soft reset, after a second press within 4 s (the button turns orange: "Reset the
  game?"). It is greyed out while paused, because the core refuses a reset then.
- **Exit:** stops the game after a second press within 4 s, with no dialog on the desktop.
- They are RMG's own actions (System > Pause, Limit FPS, Take Screenshot, Soft Reset, Shutdown),
  queued to the UI thread, so the desktop's menus and checkmarks stay in step.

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

### The Graphics tab

GLideN64's settings that apply while a game runs and show in the headset, with the choices of
GLideN64's settings window (its full texts are in the tooltips).

- **Save settings for: All games / This game,** as in GLideN64's settings window. All games
  writes `GLideN64.ini` (the current profile). This game writes the game's section of the user's
  `GLideN64.custom.ini` (`[SUPER%20MARIO%2064]`). It starts on This game when "Use per-game
  settings" is on and the game has a section of its own (the user's, or GLideN64's shared one in
  `Data`), else on All games.
- **The rows:**
  - Enhancements: internal resolution (the N64's own, 2x to 16x; "Same as output (4x in VR)" while
    it is the saved value), anti-aliasing (none, FXAA, MSAA up to the GPU's maximum), anisotropic
    filtering, bilinear filtering, colored halos.
  - Texture enhancement: filter, enhancement (xBRZ...), color banding, backgrounds, texture pack and
    its full transparencies.
  - Emulation: N64-style mip-mapping, per-pixel lighting, pixel coverage, inaccurate texture
    coordinates, async shaders.
  - Dithering, gamma (custom correction and its level), 2D elements (native-res 2D, black lines,
    native-res bounds, background mode).
  - Frame buffer: the color, depth and auxiliary copies to N64 memory, the buffer swap, emulator
    help, rendering the N64 frame buffer, depth to the main buffer, N64-style depth compare (which
    turns MSAA into FXAA, as GLideN64's window does), forcing the depth clear.
  - Left out: what VR sets itself (window sizes, vsync, threaded video, overscan, frame buffer
    emulation), aspect ratio, the OSD, hotkeys, texture paths and caches, debug, profiles.
- **What the rows show:** the chosen target's values, as GLideN64's window shows the file it saves
  to: under All games the all-games values, under This game the game's (its own, else all games').
  A row the game's section sets has a blue label. Under All games it can still be changed: the
  change is saved for the other games, the game keeps its own value (its tooltip gives it), and
  the result says so ("Anisotropic filter: 2x, saved for all games; this game keeps its own 4x"),
  with no restart. Under This game, choosing the all-games value takes the key out of the section.
- **Saving:** only the changed key is written, so VR's forced values never reach the files. The
  first change for a game with no section of the user's copies GLideN64's shared section for it
  first, so its fixes keep applying. With "Use per-game settings" off, a change for This game turns
  it on, and the game's own values apply with it.
- **Applying:** GLideN64 applies the changes at the first VI 0.3 s after the last one, as after its
  settings window: it rebuilds its frame buffers, textures and shaders (30 to 90 ms). The first
  time a setting that changes GLideN64's shaders takes a new value (bilinear mode, halos, depth
  compare...), GLideN64 compiles its known shaders again, about 1 to 2 s. While paused, changes
  wait for the game to resume, and the tab says so. The footer and the toast give the result:
  "Anisotropic filter: 4x, saved for this game; applied in 35 ms".
- The gamma level's [-] / [+] and slider send their value once it stops moving for 0.4 s.

### The Controllers tab

One mapping for every game, in the [VR] settings: which VR input plays each N64 input.

- **Plays as:** the N64 controller the VR controllers play (Controller 1 to 4, or None), on top
  of the input plugin's settings for it. It applies when the next game starts.
- **Rumble:** how strongly the VR controllers vibrate when the game runs the rumble pak (0: off).
- **Left-handed:** swaps the hands for the game. Each hand plays the other's role: the sticks,
  triggers and grips, A and B with X and Y, and the stick clicks. The menu's toggle moves to the
  right thumbstick click. The lasers are not affected. The rows show the inputs as the hands play
  them (A: "Left X"), while the keys keep naming them for a right-handed player.
- **Mapping:** a row per N64 input (A, B, Z, L, R, Start, the C buttons, the D-pad, the analog
  stick) with its VR input in words, and **Clear** (none).
- **To bind**, select a row's VR input. It turns purple: let go of everything, then press the VR
  input to use within 10 s. For a pair, hold one input and press a second one: the first becomes
  the modifier, as the right grip is for the D-pad. The binding is set once everything is let go,
  with a short pulse in both hands. The menu's toggle cancels, and so do the 10 s. While binding,
  the lasers select nothing and the thumbsticks do not scroll, so any input can be pressed.
- The analog stick's row takes a whole thumbstick: the first one moved.
- **Reset to defaults** (a second press within 4 s) puts every row back. Left-handed stays as it
  is.
- Changes apply within a second. The config file is written a second after the last change.

#### The mapping keys ([VR])

| Key | N64 input | Default |
|---|---|---|
| `MapA`, `MapB` | A, B | `A`, `B` |
| `MapZ` | Z | `LeftTrigger` |
| `MapL`, `MapR` | L, R | `LeftGrip`, `RightTrigger` |
| `MapStart` | Start | `Menu` |
| `MapCUp`, `MapCDown`, `MapCLeft`, `MapCRight` | the C buttons | `RightStickUp`, `RightStickDown`, `RightStickLeft`, `RightStickRight` |
| `MapDUp`, `MapDDown`, `MapDLeft`, `MapDRight` | the D-pad | `RightGrip+RightStickUp`, and so on |
| `MapStick` | the analog stick | `LeftStick` |
| `LeftHanded` | (the hands swapped) | `False` |

- A value is a VR input's name, `Modifier+Input`, or empty for none. The names, in any case:
  `A`, `B`, `X`, `Y` (the left controller's buttons), `Menu`, `RightStickClick`, `LeftTrigger`,
  `RightTrigger`, `LeftGrip`, `RightGrip`, `LeftStickUp/Down/Left/Right` and
  `RightStickUp/Down/Left/Right`. `MapStick` takes `LeftStick` or `RightStick`. The left
  thumbstick's click opens the menu and can't be bound.
- Triggers, grips and stick directions count as pressed past 0.5, and as released below 0.35.
- While a modifier is held, a plain binding of the same input plays nothing. With the defaults,
  the right grip and the right stick play the D-pad, and not the C buttons.
- Start's input, whichever it is: a tap is Start, when it is let go; held 0.6 s, it recentres
  the view.
- An unknown value plays the default, with a warning in the log.
- The log describes the mapping when the session starts, and each time it changes ("VR:
  controller mapping changed: A = A, B = B, ...").

### The Savestates tab

- **Slots 0 to 9:** the same files as the desktop's slots, with their dates, or Empty. **Save**
  on a used slot asks "Overwrite?", and **Load** asks "Load?": a second press within 4 s does it.
  Load is greyed out on an empty slot. The desktop's selected slot does not change.
- **Undo Load State:** before each load, the game is saved to `<game>.undo_load.st` next to the
  slots. This button loads it back. Its tooltip gives the date.
- **Undo Save State:** before a used slot is overwritten, its file is kept as
  `<game>.undo_save.st<slot>`. This button puts it back in its slot (the last overwrite only).
- Both Undos also take a second press. The result shows in the footer and in the toast: "Saved
  to slot 3", "Loaded slot 3", "Could not load slot 3"...
- The core runs one savestate job at a time, so the menu runs its steps in order on the emulation
  thread: the backup's save, then the load, each waiting for the core's state callback (5 s at
  most). While paused, it steps one frame for each. The buttons are greyed out while a job runs.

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
- **The mapping** (`vr_input.c`, `vr_config.c`): each VR input's state is worked out once per
  update, with its own hysteresis, from the game's copy of the hands (mirrored when left-handed).
  Then each N64 input takes its binding's state, with the modifier rule, and the analog stick
  follows its thumbstick. The [VR] keys are read again within a second (`vr_config_reload_live`).
- **Binding:** the frame gives RMG the hands' raw inputs (the sticks, triggers, grips and
  buttons). `VR_MenuSetCapture` turns off the menu's selects, scrolling and toggle while the
  Controllers tab waits for an input. RMG reads the inputs itself, cancels on the toggle, and
  writes the key.
- **GLideN64's settings** (`VRAgentApi.h` version 5, `src/VR/VRGraphics.*`):
  `VRAgent_GetGraphics` gives the tab's 36 keys (the value in use, the all-games value, the
  game's), where the game's section comes from, and the GPU's MSAA and anisotropy limits.
  `VRAgent_SetGraphics` writes one key for a target (all games, this game, or not saved) with
  QSettings (`GLideNUI/Settings.cpp`, `vr_settings_file`), and queues it. At the VI (`VI.cpp`), the
  queued keys go into `config`, `config.validate()` and VR's overrides run again, and
  `dwnd().restart()` is applied there and then (`resizeWindow`), as after GLideN64's settings
  window. GLideN64's hotkey path (`stop()` / `start()`) is not used: it would end the VR session.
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
| `VR_MenuSetCapture(on)` | while on and the menu open, selects, scrolling, the toggle and the menu button's close are ignored, so that any input can be bound; off again when the menu closes |

API version 1.2 (`0x010200`) appends `inputs` (the hands' sticks, triggers, grips and buttons:
`M64VR_MENU_INPUT_A`, `B`, `MENU`, `LEFT_STICK`, `X`, `Y`, `RIGHT_STICK`) and `capture` to
`m64p_vr_menu_frame`. RMG reads them only when the frame's size covers them.

Image rows: the callback draws as on a GL screen (its first row in memory is the bottom one); the
positions in the frame are from the top left, in canvas pixels.

For tests, `api/m64p_agent.h` adds `Agent_SetVRAim` (aim poses, or a canvas point the hand points
at), the left thumbstick click in `Agent_SetVRHands` (button 8; X, Y and the right thumbstick
click are 0x10, 0x20 and 0x40), `Agent_GetVRMenu` (the state) and `Agent_ReadVRMenu` (the
panel's image). The simulated headset's pad has the inputs `x`, `y` and `rs` too.

## The agent

- `vr_menu` (RMG's Agent Server): `state`, `open` (with `tab`), `close`, `toggle` (the
  thumbstick click: the right one when left-handed), `point` and `click` at a canvas pixel, `aim`
  (yaw and pitch, off the panel), `trigger`, `scroll`, `pick`, `release` (gives the tracked aim
  back), and `image` (the panel's last image, over grey). When neither the menu nor the toast
  shows, the image is the last one drawn. While the Controllers tab binds an input, `state` says
  which, and in what phase.
- `list_graphics_settings` lists the Graphics tab's keys (in use, all games, this game).
  `set_graphics_setting` changes one for the running game without saving it, and waits until
  GLideN64 has applied it; only the menu saves.
- `set_vr_controls` takes the buttons `a`, `b`, `x`, `y`, `menu`, `left_stick` and
  `right_stick`; they go through the mapping. The `Map*` keys and `LeftHanded` are VR settings
  (`list_vr_settings`, `set_vr_setting`).
- `python tools/vr/agent_check.py --menu` opens the menu and reads its image, opens each tab
  (checked in the image), lists the mapping keys, starts binding N64 A and cancels it with the
  toggle, changes the anisotropic filtering and back (not saved), clicks the Elements tab,
  scrolls, toggles the menu, picks on the game above the panel, then closes the menu and gives the
  aim back. It changes no rule or saved setting.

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
- Main tab: Pause and Resume; Fast Forward at 241 VI/s, then back on; a screenshot file; Reset
  greyed out while paused, then the orange confirm and the game back at its title; Exit's confirm,
  then the game stopped with no dialog.
- The mapping, read in the game's controller (`0x8033AFD8`): the defaults as before (X, Y and the
  right thumbstick click unbound, a trigger at 0.45 not pressed), B on X, Z on `RightGrip+A` (A
  alone suppressed while the grip is held), the analog stick on the right thumbstick, A cleared,
  Left-handed, and a bad value playing the default with one warning. 33 checks.
- Start on Y: a tap is Start once let go, the menu button no longer is, and a hold recentres.
- Binding: A on the right trigger (the trigger pressed during the binding does not click the
  panel), B on `LeftGrip+Y`, the analog stick on the right thumbstick (a button pressed first
  ignored), the toggle cancelling with the menu staying open, the 10 s timeout, Clear, Reset to
  defaults with its confirm, and Left-handed (mirrored rows, the right thumbstick click closing
  the menu).
- Savestates, running and paused: a save to an empty slot, an overwrite with its confirm, a load
  (the overwritten state), Undo Load (the state before the load) and Undo Save (the first save
  back). While paused, the game's timer read back matches exactly.
- The release test (inputs held as the menu closes) still passes its 11 checks.
- Graphics, through the agent: internal resolution 4x, 2x, 6x and 1x (blocky at 1x, sharp at 6x in
  the eye pictures), MSAA 4x, FXAA, xBRZ, each applied in 30 to 90 ms with the game running and the
  files unchanged. Twenty changes in a row: no GL error, the working set steady (451 to 454 MB),
  and still 30 fps at 60 VI/s.
- Graphics, through the menu (the files compared before and after each change): anisotropy 4x for
  this game added only that key to the game's section, and Off (the all-games value) took it out;
  bilinear 3 point for all games changed only that key in `GLideN64.ini`; under All games the
  game's row (4x) showed the all-games Off, and 2x there changed only `GLideN64.ini`, with no
  restart and 4x still in use; MSAA 4x then N64 depth compare Fast wrote
  `N64DepthCompare=1` and `fxaa=1` and took `multisampling` out, and the AA list lost its MSAA
  items; five gamma [+] presses wrote 2.5 once; a change while paused waited, then applied on
  resume. Mario Kart 64 with "Use per-game settings" off and only GLideN64's shared section: This
  game turned the option on, made the user's section from the shared one plus the key, and
  applied the game's values with it in one restart. Afterwards, every file equal to before.

## Later, on request

The grab bar to move the panel; a statistics tab; a preview of the element under a resting
laser.
