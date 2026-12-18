# Agent Server (MCP)

RMG-VR can run an embedded MCP server, so that an AI agent (Claude Code or any MCP client) can
help the user make N64 games comfortable in VR. It is a port of DolphinXR's Agent Server
(`Source/Core/Core/AgentServer`, `docs/VR/Agent-Server.md` there). No model or key ships with
it: the user's own agent connects to it. The server is off by default.

Milestones:
- A1: the server, emulation control, screenshots of RMG's window, the log.
- A2: VR settings, the agent's head and VR controllers, the N64 controller, screenshots of each
  eye.
- A3: GLideN64 draw captures, previews and element rules.
- A4: RDRAM reads and writes, memory search, GameShark codes.
- A5: the core's debugger (breakpoints, watchpoints, steps, registers), traces and a call
  profile, code patches measured against a baseline, the frame rate.
- R1: issue reports (System > Issue Report, F6) and their tools; see `Issue-Report.md`.
- **R2 (this version):** Record Issue (Shift+F6): the controllers' input recorded from a savestate,
  played back, drawn frame by frame; see `Issue-Report.md`.

## Setup

Settings > VR > Agent Server (MCP): check the group. The default port is 7364. The server starts
with RMG, so the agent can read the status and the log before a game starts. In Claude Code:

```sh
claude mcp add --transport http rmg-vr http://127.0.0.1:7364/mcp
```

or the `.mcp.json` at the root of this repository, which also raises the client timeout (frame
steps and boots take time):

```json
{"mcpServers": {"rmg-vr": {"type": "http", "url": "http://127.0.0.1:7364/mcp", "timeout": 600000}}}
```

**Settings.** RMG's own section of `mupen64plus.cfg` (not the core's `[VR]`):
- `AgentServer`: bool, default false.
- `AgentServerPort`: default 7364.
- `AgentServerToken`: string, default "". When it is set, clients must send
  `Authorization: Bearer <token>`.

The dialog's status line says whether the server runs (or why not, e.g. the port is taken).

**Security.** As in DolphinXR:
- The server binds `127.0.0.1` only.
- `Host` must be a loopback name. A request whose `Origin` is not a loopback origin gets 403,
  which blocks DNS rebinding from web pages.
- Only POST is accepted (405 otherwise).

## Protocol

Streamable HTTP with a single `POST /mcp` endpoint. Every response is `application/json` (no
SSE), and the server keeps no sessions. Both protocol eras:
- **Modern, 2026-07-28.** No handshake: each request carries
  `_meta["io.modelcontextprotocol/protocolVersion"]`, and `server/discover` is implemented. The
  `MCP-Protocol-Version`, `Mcp-Method` and `Mcp-Name` headers must match the body (400, -32020);
  an unsupported version gets 400, -32022, with `data.supported`; an unknown method gets 404,
  -32601.
- **Legacy, 2025-03-26, 2025-06-18 and 2025-11-25.** `initialize`, `notifications/initialized`
  (202), then `tools/list` and `tools/call`.

`initialize` and `server/discover` return the agent instructions (`Agent/Instructions.cpp`).
`tools/call` reports arguments that are not in the tool's schema; they are usually typos.

## Tools

| Group | Tools |
|---|---|
| Emulation | `get_status` (anytime: state, ROM name and MD5, speed, the VR session, VI and frame counters, the ROM started last, the running call), `cancel_tool` (anytime), `pause`, `resume`, `advance_frames`, `set_speed` (turbo: the speed limiter off; speed factor) |
| Savestates | `save_state` / `load_state` / `list_states`. Labels go to `<save state directory>/agent/<MD5>-<label>.st`. The user's slots 0-9 are loaded on request and written only with `overwrite_user_slot=true`. |
| Lifecycle | `boot_game` (a path, or the ROM started last), `stop_game` (anytime), `restart_game`, `reset_game` (soft, or `hard=true`), `quit_rmg` (anytime). No confirmation dialogs. |
| Screenshot | `screenshot` (anytime: PNG, `max_width` per picture, `advance`; `eyes`: in a VR session `auto` gives both eye pictures side by side, else RMG's window; `desktop`, `left`, `right`, `both`) |
| Log | `read_log` (anytime: what RMG's log window gets, plus the server's own `[Agent]` lines; `regex`, `level`, `since_seq`, `max_lines`) |
| VR settings (A2) | `list_vr_settings`, `get_vr_setting`, `set_vr_setting` (global `[VR]` keys, or `scope=game`: the ROM's `VR_*` keys; `value` null is the default, or for a game key, not set), `save_vr_settings`, `reset_vr_settings` |
| GLideN64 graphics | `list_graphics_settings` (the VR menu's Graphics tab's keys: in use, all games, this game), `set_graphics_setting` (applied for the running game, not saved; waits until GLideN64 has restarted with it) |
| VR session (A2) | `recenter_vr`, `set_vr_pose` / `clear_vr_pose` (the agent's head: yaw, pitch, roll in degrees, position in metres from home), `set_vr_controls` / `clear_vr_controls` (the VR controllers' sticks, triggers, grips and buttons: A, B, X, Y, menu and the stick clicks, through the VR mapping) |
| N64 controller (A2) | `press_input` (steps of buttons and stick timed in VIs, then a screenshot), `list_input_controls` |
| Draws (A3) | `capture_frame` (1 to 60 game frames; steps them when paused), `frame_summary`, `list_elements` (the draws grouped by signature, `e<n>`), `list_draws` (`f<frame>#<index>`; filters, pages), `get_draw` |
| Previews (A3) | `set_preview` (`skip` hides the selected draws, `isolate` all the others; by elements, draws, textures, combiners or kinds), `clear_preview` |
| Element rules (A3) | `list_element_rules` (`r<n>`), `set_element_rule`, `remove_element_rule`, `save_element_rules`, `discard_element_rules` |
| Memory (A4) | `read_memory` (an address or a path `[[base]+o1]+o2`; u8 to f64, string), `write_memory` (once; shows what it replaced), `dump_struct` (each word's likely meaning; `label`, `compare_to`), `find_pointer_paths` (`check` keeps the paths that still lead to the object), `watch_memory` (up to 16 addresses at every VI), `cheat_search` (`new`, `next`, `results`) |
| Codes (A4) | `list_codes`, `add_code`, `set_code_enabled`, `remove_code` (the user's GameShark codes, as RMG's Cheats dialog), `set_temporary_code` (the core's cheat engine only), `test_memory_write` (with and without writes, from a reference savestate) |
| CPU (A5) | `set_cpu_emulator` (dynamic recompiler, cached or pure interpreter, or back to the game's; during the game, without a restart, nothing saved) |
| Debugger (A5) | `set_breakpoint` (an address or path; a register condition; `on_return` stops after each return of the function; `log_only` records without stopping), `set_watchpoint` (reads and/or writes of 1 to 8 bytes; a condition on the value), `remove_breakpoint`, `list_breakpoints`, `continue` (runs until the next stop, with a timeout), `step_instruction`, `break_now`, `get_registers`, `set_register`, `get_callstack` (a guess: ra and return addresses found on the stack), `disassemble` (a count, code before, or `whole_function`: returns, calls, float compares, places setting v0 to 0/1) |
| Traces (A5) | `trace_function` (calls per VI and frame, callers, a0-a3 histograms, v0 and f0 at return), `trace_memory` (accesses grouped by instruction, with values), `profile_functions` (every function called, per VI, with its shape: where a culling hunt starts) |
| Experiments (A5) | `test_patches` (up to 12 code patches: `return_0`, `return_1`, `return_void`, `nop`, `branch_always`, `branch_never` or raw words, each run from a reference savestate against a baseline: frames per VI, hangs, draws of one frame, screenshots; nothing stays), `save_patch_as_code` (81 lines in the user's cheat file; asks first), `measure_frame_rate` |
| Issue reports (R1, R2) | `list_reports`, `get_report`, `load_report` (the report's savestate stepped to its picture; `pose`; its capture becomes the last one), `create_report` (notes and pins; each pin finds its draw and element; `recording=true` saves a recording), `set_report_status` (open, fix ready, confirmed, still there); R2: `record_report` (start, cancel, status), `play_report` (to the end with the drift, or `frame=N`), `render_report_frames`. See `Issue-Report.md`. |

## How it is built

```
Claude Code --HTTP POST /mcp (127.0.0.1:7364)--> RMG.exe
  Source/RMG/Agent/            server, protocol, tools: the RMG-Agent library (C++20)
    Frontend.hpp               what the rest of RMG uses (C++17): settings, frontend actions, callbacks
    HttpServer, McpServer, ToolRegistry, CallGate, LogBuffer: ported from DolphinXR
    Server                     singleton: starts and stops with the settings
    EmuThread                  jobs for the emulation thread, run from the core's agent tick
    ToolHelpers, Tools/*       the tools
  RMG-Core/Agent.*             the core's Agent_* functions, looked up by name
  mupen64plus-core src/agent/  the tick, the counters, Agent_ReadScreen (api/m64p_agent.h);
                               agent_debug.c: the debugger functions (A5)
  mupen64plus-core src/debugger/  the core's debugger, extended for the agent (A5)
```

- **The server lives in RMG**, which owns the process, the settings and the UI, and has Qt for
  PNG encoding and UI-thread calls. The core gets small C entry points looked up by name, as the
  `VR_*` ones: a core without them runs, and the tools that need them say so.
- **Ported from DolphinXR:** `HttpServer` (SFML sockets replaced by plain Winsock/POSIX
  sockets), `McpServer`, `ToolRegistry`, `CallGate`, `LogBuffer` and the instructions pattern.
  picojson comes from Dolphin's `Externals/picojson` (`Source/3rdParty/picojson`).
- **C++20 in its own library.** The rest of RMG builds as C++17; the agent code uses
  `std::format` and `std::span`, so it is the static library `RMG-Agent`, and RMG's files include
  only `Agent/Frontend.hpp`.

### Threads

| Work | How |
|---|---|
| HTTP | A listener thread, and a thread per request; `CallGate` lets tool calls in one at a time |
| Emulation control | RMG-Core calls (pause, resume, frame advance, savestates, speed): core commands, safe from any thread |
| Emulation thread | The core calls the agent tick (`Agent_SetTick`) after each VI (`new_vi`), before the video plugin presents a picture (its render callback) and in the pause loop. `EmuThread` runs queued jobs there: a job that reads the picture runs before a present, or in the pause loop; the others after a VI or in the pause loop. |
| UI thread | `FrontendActions` set by `MainWindow`, queued with `QMetaObject::invokeMethod`: boot, stop, quit; `busy` reads whether RMG's emulation thread runs |

Rules carried over from DolphinXR: every wait has a timeout; no exception crosses into RMG or
the core (the tick catches everything); jobs on the emulation thread never wait for another
thread.

### Calls in parallel

As in DolphinXR: a call that finds another one running waits while that one is quick (up to 60
s); once the running call lets emulation run (`advance_frames` with more than one frame, boot,
restart), waiting and later calls are refused at once with its name. The `anytime` tools skip the
gate: `get_status`, `screenshot` (not with `advance`), `read_log`, `cancel_tool`, `stop_game` and
`quit_rmg`. `cancel_tool`, `stop_game`, `quit_rmg` and the client's `notifications/cancelled`
set the running call's cancel flag; its waits end at their next check.

### Pausing, frame steps and savestates

- `pause` sends `M64CMD_PAUSE`. The core pauses at the next VI, so the tool waits until a tick
  comes from the pause loop.
- `advance_frames` sends `M64CMD_ADVANCE_FRAME` per frame. The core runs until `new_frame` (the
  RSP finished a display list) and pauses at the VI after it. The tool waits for the frame
  counter, then for a pause loop tick.
- Savestate jobs run only inside emulation (at interrupts, `interrupt.c`). While paused,
  `save_state` and `load_state` step one frame so the job runs; emulation stays paused. Both
  wait for the core's report (`M64CORE_STATE_SAVECOMPLETE` / `LOADCOMPLETE`, RMG's
  `SaveStateSaved` / `SaveStateLoaded` state callbacks).

### Screenshots

`Agent_ReadScreen` calls the video plugin's `readScreen`. In the tick before a present it reads
the back buffer, which holds the new picture (where mupen64plus takes its own screenshots); in
the other ticks it reads the front buffer, the picture on screen. A running game is captured at
its next present; a paused one (or one that stopped drawing) from the front buffer. Rows come
bottom-up from OpenGL; RMG-Core flips them.

### VR (A2)

- **Eye pictures.** The core copies each eye image when the plugin releases it
  (`vr_agent_released`, before `xrReleaseSwapchainImage`; the simulator's release too), with
  `glCopyImageSubData` into an RGBA8 texture: the swapchain may be `GL_SRGB8_ALPHA8`, and a raw
  copy keeps the stored values (a blit could decode them). The copies of both eyes become the
  captured picture when the plugin submits them (a mono screen quad uses the left copy for both).
  `Agent_ReadEye` reads it back (`glGetTexImage`) on the emulation thread, which owns the GL
  context, and crops the submitted rectangle. Copies cost one image copy per eye and picture, so
  they run only while an agent works: each tool call renews ten minutes (`Agent_SetEyeCapture`,
  `McpServerOptions::on_call`), and the server stops them when it stops.
- **What the headset shows.** Games draw one to three frames ahead of the picture on screen, so
  a picture shows a change (a pose, a setting) only once it was drawn with views located after
  the change. GLideN64 puts the `frame_id` of those views in each submit; `Agent_GetVRInfo`
  gives the last located `frame_id` and the captured picture's. `set_vr_pose`, `clear_vr_pose`,
  `recenter_vr`, `set_vr_setting` and `reset_vr_settings` wait for a picture with `frame_id` 2
  past the one located at the change (one may have been in progress); when paused, they let the
  headset locate those views (it keeps doing so while paused), then step frames until such a
  picture is shown (Super Mario 64 and Mario Kart 64: 3 or 4 steps). A running screenshot waits
  for one too. Settings first wait 1.2 s: the core reads
  `[VR]` again once a second while the game runs (not while paused, when RMG's Settings dialog
  may be writing them), GLideN64 its settings and the game's keys once a second at frames; when
  paused, one frame step lets them read.
- **The agent's head.** `Agent_SetVRHead` replaces the tracked head in `vr_views_update`. Home
  still follows the tracked head; the agent's head is posed from home, and each eye keeps its
  offset and rotation from the tracked head (the IPD and canted displays stay right). The views
  are then used as if tracked: rendered from and submitted with. Angles as in DolphinXR:
  positive yaw turns right, positive pitch looks up, positive roll tilts left. `get_status`
  reads the head back from the rig views.
- **The VR controllers.** `Agent_SetVRHands` replaces the controllers' state in
  `vr_input_update`, before the mapping to the N64 controller (`[VR] ControllerPort`).
- **The N64 controller.** `Agent_SetPad` merges into the input plugin's state in
  `input_plugin_compat.c` after the VR controllers: buttons are added, the stick replaces
  theirs, and the controller is plugged in while the agent holds it. `press_input` runs each step
  on the VI counter (resuming a paused game, pausing it again after), then releases the pad.
- **Settings on the UI thread.** RMG-Core's settings functions keep static state and are not
  thread-safe, so the settings tools run on RMG's UI thread (`FrontendActions::post`,
  `RunOnUiThread`). A game key is unset by deleting it (`CoreSettingsDeleteKey`): for the camera
  keys, presence alone is an override. The agent's changes stay in memory until
  `save_vr_settings`; `reset_vr_settings` puts back the values they replaced, and so does
  stopping the server.
- **RMG's own saves.** RMG writes the whole config file at each game start, when it closes, and
  from its dialogs. A save hook in RMG-Core (`CoreSettingsSetSaveHook`) runs around each save:
  before it, the server writes the replaced values back for the settings it changed (so they
  reach the file as they were), and after it, writes its values again. A setting whose value
  is no longer the agent's was changed by the user (in a dialog): it is theirs, and the server
  forgets it.

### Draws and element rules (A3)

GLideN64's element system (`src/VR/VRElements.h`) places each draw of an immersive picture: the
3D scene in the world, 2D automatically (`VRStereo`), or as a rule of the game asks. A draw's
signature is its kind (scene, inset, flat, texrect, fillrect), whether the frame's 3D came before
it, its texture's cache key and its combiner key (fill rects: `0x80...` with the fill colour; copy
mode: `0x4000000000000000`; a frame buffer as texture: `0xFB...` with its size). Rules live in
`<user config>/GLideN64-VR/<ROM name>.ini`, which the headset picker (numeric keypad) writes.

- **Plugin exports.** `VR/VRAgentApi.h` (C, looked up by name, optional like the core's):
  `VRAgent_GetVersion`, `_GetInfo`, `_Capture`, `_GetDraws`, `_SetPreview`, `_GetRules`,
  `_SetRule`, `_SaveRules`, `_DiscardRules` (version 2 adds the draw map's, version 3
  `_SetRuleEx`). RMG-Core includes the header from the vendored
  GLideN64 and looks the functions up in the video plugin at each call
  (`CorePluginsGetSymbol`); another video plugin only loses these tools.
- **Threads.** Elements and the capture live on the thread that runs the display lists, the
  emulation thread: the tools call the exports from the agent tick after a VI or in the pause
  loop, between display lists. The preview alone has a lock, so the server can clear it from
  the UI thread when it stops.
- **Capture** (`VR/VRAgent.cpp`). `Elements::draw` records each draw of the left eye's walk
  (signature, bounds in N64 pixels, viewport, vertices, colour image, RDP modes, the texture
  of the signature's tile, the automatic placement, the matching rule, the result). Recording
  starts when the next game frame starts (`Elements::endFrame`) and ends when the one after
  the last starts, so a paused capture of one frame takes two steps. At most 32768 draws. RMG
  copies them and groups them by signature into elements, numbered in drawing order; the
  numbers change with each capture.
- **Previews** hide draws by signature fields (any matcher selects a draw): `skip` the selected
  ones, `isolate` the others. DolphinXR's pink mode needs a shader change in every generated
  shader; skip and isolate show the same thing without one. A preview ends with the game, or
  when the server stops.
- **Rules session.** Agent edits apply over the file's rules at once and are written only by
  `save_element_rules` (the whole rules list, as the picker writes it). An edit equal to the
  file's rule is no edit; removing a file rule is an edit until saved. A picker change first
  drops the agent's unsaved edits (logged, and counted in `list_element_rules`), then saves:
  the user's change wins. Unsaved edits end with the game. In the rules test mode
  (`M64P_VR_RULES_DIR`), saving the game's settings writes the file's rules, not the edits.
- **What the headset shows.** Previews and rules apply to the next draws; the tools wait for a
  picture drawn after the change as the VR tools do (`ShowVRChange`).
- **Depth compare filter** (VRAgent version 3, `VRAgent_SetRuleEx`, `vragent_rule.depth`). A
  rule may match only the draws whose depth compare (the render mode's Z_CMP, other mode L bit
  4) is on, or off: `set_element_rule ... depth_compare=off`. Rayman 2's dialogue letters are
  scene draws after the 3D that share their combiner with its water shimmer; only the water
  compares depth, so `match=combiner depth_compare=off placement=screen` moves every letter to
  the virtual screen and leaves the water in the scene. In the rules file it is a seventh field,
  `DepthCompareOn` or `DepthCompareOff`; a filtered rule comes before an unfiltered one of the
  same match. `get_draw` shows each draw's depth compare. RMG-Core reads a version 2 plugin's
  rules too (without the field); its rules can't be filtered.
- **Sprites in the scene.** A texrect after the 3D with prim depth and depth compare (Rayman 2's
  lums, Murphy's eyes) gets the automatic placement `scene`: it is drawn in the 3D scene at the
  distance its depth gives (see `VR/VRStereo.h`), not on the virtual screen.
- **Backdrop placement** (`Placement::Backdrop`, `VRAGENT_PLACE_BACKDROP`, `Backdrop` in the
  rules file, `set_element_rule placement=backdrop`). At infinity like `background`, but drawn
  there directly: the game's BackgroundMode (Fill, Stretch, Sphere, Tile) doesn't continue it
  around, so the rest of the view stays black. For a title screen's picture behind its 3D:
  `screen` put Super Mario 64's title picture in front of Mario's head, and `background` gave it
  Sphere's streaks. Super Mario 64 (four flat textures, combiner `00FFFFFFFFFCF87C`) and Mario
  Kart 64 (`TexRect 0 ... 00FFFFFFFFFCF279 Combiner`, also used by the races' HUD after the 3D)
  have these rules. A level's own sky keeps its rule and the background mode.

### Memory and codes (A4)

- **Core functions** (`api/m64p_agent.h`): `Agent_GetMemoryInfo` (RDRAM size, the ROM header's
  entry point), `Agent_ReadMemory` and `Agent_WriteMemory` (physical addresses, big-endian
  bytes, emulation thread). RDRAM holds the N64's words as host words, so bytes go through `S8`;
  a write invalidates the recompiled code at its KSEG0 and KSEG1 addresses, as the cheat engine
  does.
- **Addresses.** KSEG0 (`0x80000000`), KSEG1 (`0xA0000000`) or physical; since A5 also
  TLB-mapped ones, where the CPU finds them now (see the A5 section). A pointer is a KSEG0 or
  KSEG1 address inside RDRAM.
- **Pointer paths** (`Agent/PointerScan.*`, DolphinXR's `PointerScan` on big-endian RDRAM): a
  breadth-first search from the target over an index of every aligned pointer, sorted by
  value. Paths start in the game's fixed data. Games built with libultra clear their bss in the
  entry code (`entry.s`: `t0` = start, `t1` = size, set with `lui`/`addiu`/`ori`, then a
  `bnez t1` loop): the decoder runs the instructions before the loop, giving the boot segment
  `[entry, bss)` and the bss. Otherwise, the megabyte the boot code copies from the ROM. A boot
  segment under 256 KB is a loader (Ocarina of Time's is 43 KB and loads its code segment at
  `800110A0`): the result says to give `static_ranges` for the main code.
  `static_ranges` overrides both. Code and data share the boot segment, so code is searched too
  (an `lb` from `$v0` can look like a pointer); `check` in another state removes such chance
  paths.
- **Searches on copies.** `find_pointer_paths`, `check` and `cheat_search` copy RDRAM in one
  emulation-thread job (8 MB takes a few milliseconds), then work on the copy. A cheat search
  keeps the candidate addresses and the copy of its last search; before the first filter it
  keeps every position without listing them.
- **Every VI.** `EmuThread::SetViHook` calls a function after each VI (not while paused):
  `watch_memory` samples there.
- **GameShark codes.** The user's codes go through RMG-Core's `Cheats` on the UI thread, as the
  Cheats dialog does: the user file `Cheats-User/<CRC1>-<CRC2>-<country>.cht`, the enabled state
  and option in the settings (`<MD5> Cheats`), saved with `CoreSettingsSave`, then
  `CoreApplyCheats`. RMG-Core writes the user file from its last loaded copy of the files, so
  `add_code` and `remove_code` load them again first; for a game without any cheat file, that
  copy may be another game's, and `CoreApplyCheats` empties it. `CoreApplyCheats` re-creates
  every enabled code in the core, which then forgets what they replaced: a code disabled after
  such an apply leaves its values in memory (load a savestate for a clean state).
- **Temporary codes** (`CoreAgentSetCheat`, the core's `CoreAddCheat`/`CoreCheatEnabled`) live
  in the core's cheat engine only: it writes them at each VI and, disabled, puts back what its
  80/81 codes replaced. Each change gets a new name in the core, so the old codes restore before
  the new ones save the values they replace. RMG's `CoreApplyCheats` leaves them alone; they end
  with the game, and the server turns them off when it stops.
- **`test_memory_write`** converts writes to 80/81 codes (a word is two 81 codes) and runs them
  as a temporary code; `every_vi=false` writes once instead. Each run (the baseline, then the
  writes) loads the reference savestate paused, applies, resumes (turbo by default), settles,
  measures frames per VI on the frame counter (hung after `hang_ms` without a new frame), counts
  the draws of one frame with a one-frame capture in a VR session, and takes a screenshot. Then
  the code is disabled and the reference loaded again.

### Debugger and experiments (A5)

- **Build.** RMG builds the core with `DEBUGGER=1 DEBUGGER_NO_DISASM=1`. The debugger's hooks
  are in the interpreters only, so a debugger build costs nothing with the dynamic recompiler
  (measured on Super Mario 64: 550-640 VIs per second unthrottled, as without). Without it, the
  `Agent_Debug*` functions answer `M64ERR_UNSUPPORTED` and the tools say the core has no
  debugger. The interpreters' per-block info messages of debugger builds became verbose.
- **The CPU emulator changes during the game.** Breakpoints need the pure interpreter: the
  recompiler has no per-instruction hook and reads RDRAM directly, past the memory handlers
  watchpoints use. `Agent_SetCpuEmulator` asks the core for another emulator; the current one
  stops at the end of its next interrupt (where savestates are taken, not while a jump is
  pending), and `run_r4300` goes on with the other from the PC a savestate would record. The
  first breakpoint switches to the pure interpreter; removing the agent's last one switches back
  to the game's emulator, if the agent made the switch (the request is kept, so a breakpoint set
  before that switch happens cancels it). Measured unthrottled: the interpreters run SM64 at
  about 110 VIs per second (1.8x full speed), Ocarina of Time at 77, Perfect Dark at 65-74; the
  debugger on costs up to 15% more. Heavy scenes in VR may drop below full speed while debugging.
- **A savestate fix found on the way.** A savestate loaded into the cached interpreter could hang
  the game (2 of 3 loads): it kept running blocks compiled before the load, and a jump left
  pending from the old state. `savestates_load_set_pc` now invalidates first, then jumps, and
  drops the pending jump.
- **Breakpoints stay in the core's own list** (what a debugger front end sees), with extras for
  the agent: an id, the agent's flag, a condition (`a0 == 0x80123456`, signed and unsigned
  compares, `&` on a register's low 32 bits or a watchpoint's value), hit counts. A 4 KB page
  filter (`g_dbg_exec_pages`) makes the per-instruction check cost the same for 1 or 100
  breakpoints. `log_only` breakpoints record hits into a ring of 32768 (pc, ra, sp, a0-a3, v0,
  f0, the address and value, the VI) that the tools drain while the game runs. Return
  breakpoints sit on each `jr ra` of a function (found by scanning it to the return after which
  none of its branches reaches further) and stop or record after the delay slot, in the caller,
  where v0 holds the result. The pure interpreter runs delay slots inside its jump, so the
  debugger hook was added there too.
- **Watchpoints use physical addresses**: the memory handlers are per 64 KB of physical memory.
  The value is decoded from the instruction for byte and halfword accesses; a write stops before
  it happens (memory still holds the old value). DMA (RSP, cartridge) is not seen.
- **The call profile** hooks the pure interpreter's `jal`/`jalr` (only while profiling) into an
  open-addressing table of 16384 (target, site) pairs; what does not fit is counted as lost.
- **At a stop** the stock debugger waits on a semaphore, freezing the emulation thread. The
  agent's wait loop instead tries the semaphore, shows a VR idle frame (the headset keeps the
  last picture, so the runtime does not time out) and runs the agent tick (point `AT_BREAK`), so
  memory, register and code jobs still run. Stop and quit end the wait. Savestates and pausing
  are refused while stopped (the core takes them at interrupts, which a stopped game never
  reaches); `continue` (or removing the agent's breakpoints) goes on.
- **Registers.** `set_register` writes GPRs, hi/lo, FPRs (single or double) and the PC; the PC
  only in the pure interpreter, at an execution stop outside a delay slot.
- **TLB-mapped code** (7Fxxxxxx, 70xxxxxx in some games). `Agent_VirtualToPhysical` gives where
  the CPU finds an address now: the TLB's table (`LUT_r`) in the interpreters, the recompiler's
  own memory map with it. `Agent_ReadVirtual` reads code there, also from the cartridge image
  for pages the recompiler runs from it: its speed hack for GoldenEye (`tlb_speed_hacks`) maps
  the game's whole 7F segment to the ROM, so the game's TLB never maps it, and an RDRAM write
  cannot reach that code (`M64ERR_UNSUPPORTED`; the tools say so). What the games do, measured:
  Perfect Dark maps its code at fixed places (7F000000 to physical 00220000, always mapped), so
  patches hold; GoldenEye in the interpreters pages its code in and out, 4 KB at a time and to
  changing places (a hot page was unmapped a fifth of the time, and seen at two places in 10 s),
  so a patch there holds only until its page is loaded again.
- **`test_patches`.** Each run loads the reference savestate (paused: one frame is stepped),
  writes the patch where the CPU runs that code then (a TLB page is looked up again), resumes
  (turbo by default), settles, measures frames per VI (hung after `hang_ms` without a new frame),
  counts the draws of one frame in a VR session and takes a screenshot. A TLB-mapped patch is
  checked after its run: still there (held), its page moved, loaded again, or unmapped (may not
  have held). A candidate whose page is not mapped at the reference is reported as not tested.
  At the end the reference is loaded again. `save_patch_as_code` writes two 81 lines per word at
  the physical address as KSEG0 (for TLB-mapped code, valid while the game maps it there).
- **A broken RSP task freezes RMG.** A patch can make a game send the RSP a garbage task. The
  HLE RSP hands tasks it does not know to its fallback, the LLE `mupen64plus-rsp-parallel`,
  which runs a task on the emulation thread until it halts; branches inside one of its JIT
  regions do not come back to its dispatcher, so nothing interrupts a task that never halts, and
  stop and quit wait forever. Found with Perfect Dark (`return_void` at 7004B480; the stuck
  thread's stack showed `RSP::JIT::CPU::run`, the same in both CPU emulators). The tools report
  an emulation thread that has not ticked for 5 s, and the instructions tell the agent to warn
  the user before patch experiments. A budget in parallel-rsp's JIT (a counter on backward
  branches) would fix it.
- **Cleanup.** When the server stops, the agent's breakpoints are removed, the profile is turned
  off and the game goes back to its CPU emulator; when emulation ends, the core drops the
  agent's debugger state (`agent_debug_end`).

## Checks

`tools/vr/agent_check.py` (standard library) runs against a running RMG:
- the protocol: the legacy flow, the modern era with `server/discover`, -32020 header
  mismatches, -32022, 404 and 405, foreign `Origin` and `Host` (403), the token (`--token`), the
  unknown-argument note, parallel `get_status` calls;
- with `--game`: screenshots running and paused (`--out DIR` keeps them), `pause` and
  `advance_frames`, parallel gated calls, a call refused during `advance_frames frames=600`, then
  `cancel_tool`, and the agent savestate `agent-check` (saved, listed, loaded; a user slot
  refused);
- with `--vr` (a VR session showing pictures; the simulated headset, `M64P_VR_SIMULATE=1`,
  will do): the session in `get_status`, eye screenshots (both, left, right, desktop),
  `set_vr_pose` read back and cleared, `recenter_vr`, VR settings changed, a game key unset and
  all put back (nothing saved), `set_vr_controls`, a two-frame capture with `list_elements`,
  `list_draws` and `get_draw`, an isolate preview, an element rule set, listed and discarded
  (nothing saved), and `press_input`;
- with `--memory` (a game running): `read_memory` and a path read, `write_memory` written and
  put back, `dump_struct` with `compare_to`, `find_pointer_paths` and its `check`, `watch_memory`,
  a `cheat_search` narrowed to a known word, `set_temporary_code` holding a value and turned off,
  `list_codes`, and `test_memory_write` from the agent savestate `agent-check`;
- with `--debug` (a game running; RMG-VR's debugger core): `profile_functions`, `disassemble
  whole_function` and `trace_function` on a function called every frame, a breakpoint there
  (stop, frozen VI counter, registers, three steps, call stack, a savestate refused, the next
  stop), a stop after its return, a counter written every frame found with `cheat_search`, then
  `trace_memory` and a write watchpoint on it, `break_now`, `test_patches` with the function
  unchanged and with an infinite loop (hung; nothing stays; refused with GoldenEye's code under
  the recompiler), `measure_frame_rate`, and the game's CPU emulator back at the end;
- with `--reports` (a game running): `create_report` with a point and a box pin (its files; in a
  VR session's immersive picture the draw maps and a pin's draw), report.json, `list_reports` and
  index.md, `get_report`, `set_report_status` twice, `load_report` (its picture must equal the
  report's), then the report deleted and gone from index.md; then `record_report` with
  `press_input`, `create_report recording=true` (frames drawn, a pin on frame 5), `play_report`
  to the end (drift 0) and to frame 5, and that report deleted.
