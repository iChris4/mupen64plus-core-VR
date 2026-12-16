# Issue reports (System > Issue Report)

The user reports a visual issue of the running game in one folder: a savestate, the picture each
eye saw, the spot pinned on it, the draw on top there and its element, the settings and the log.
The agent reads the folder with its report tools and fixes the issue from it (an element rule, a
VR setting, a culling code). It is a port of DolphinXR's Issue Report (`docs/VR/Issue-Report.md`
there), made because most of the time went to finding *which* element was wrong, in which scene,
with which settings.

Plan: `C:\Users\Christophe\.claude\plans\this-repertory-is-for-cached-gosling.md`.

- R1: reports, the window, GLideN64's draw map, the agent tools.
- **R2 (this version):** Record (the controllers' input from a savestate), playback, the
  recording frame by frame, pins on its frames.

## Making a report

- **System > Issue Report...** opens the window. When a game is loaded it captures the frame at
  once; the game stays paused.
- **The hotkey Issue Report** (Settings > Hotkeys, default **F6**; the menu entry shows it):
  - in a VR session showing pictures, with the Issue Report window not active: the report is
    saved at once as "Issue at 14:32", marked *needs notes*, and a game that was running goes on.
    The headset shows "Issue report saved (3 need notes)" for 4 s (`VRAgent_Notice`), RMG's
    on-screen display and status bar the same line. The notes and pins come later, on the desktop
    (Saved Reports > Add Notes and Pins).
  - otherwise: as the menu entry.
- **The hotkey Record Issue** (default **Shift+F6**, the same key, so easy to find with the
  headset on) records how the issue happens (see Recordings):
  - in a VR session showing pictures, with the window not active: the first press starts
    recording (the headset shows "Recording an issue (up to 60 s)"); the second saves the report
    at once with the recording, *needs notes*, and the game goes on. The frames are drawn when
    the report is opened in the window (Saved Reports > Add Notes and Pins, with the report's
    game running), or by the agent.
  - otherwise: the first press starts recording and leaves the game the keyboard; the second
    opens the window and captures the report there, then draws the recording's frames.
- The agent's `create_report` does the same as the window, with the notes and pins as arguments;
  `record_report` starts a recording and `create_report recording=true` saves it.

The hotkeys are actions of their own (`action_IssueReport_Hotkey`, `action_RecordIssue_Hotkey`,
added to the main window once, as the volume hotkeys), so a click on the menu entry always opens
the window, even in a VR session. Like RMG's other hotkeys they work while RMG's window is the
active window.

## The folder

`<RMG data>/Reports/` (`CoreGetUserDataDirectory`; the portable build: `Bin/Release/Data/Reports`):

```
index.md                         one line per report, newest first (Made | Status | Game | Where | Title | Build)
.pending/                        captures not saved yet (deleted when the window opens again)
<GameID> <good name>/            "NSME Super Mario 64 (U) [!]"
  <YYYY-MM-DD HH-MM> <title>/    " (2)" when it exists; a second save keeps the folder
    report.md                    read first: notes, pins with their draw and element, facts, warnings, history, files
    report.json                  the same for tools (schema 1); the ROM's MD5 and names, never paths
    state.sav                    saved first; the picture is `frames_to_picture` frame steps after its load
    screenshot-left.png, screenshot-right.png     in a VR session: what each eye showed
    screenshot.png               outside a VR session: RMG's window
    screenshot-marked*.png       the same with the numbered pins and boxes (when there are pins)
    pins/<n>.txt                 the pinned draw: signature, bounds, placement, rule, RDP state, texture,
                                 its element, the set_element_rule arguments that would change it
    capture/summary.txt          the picture's draws by kind and placement (frame_summary)
    capture/draws.txt            every draw (list_draws lines)
    capture/elements.txt         the draws grouped by signature (list_elements)
    capture/draws.bin            the draws as GLideN64 gave them (vragent_draw), read back by the window and load_report
    capture/drawmap-left.png, drawmap-right.png   the draw on top in each cell: index + 1, 24-bit RGB (R high; 0: none)
    capture/drawmap.txt          how the maps were made, sizes, samples, time
    vr/head.json                 the head pose and each eye's field of view at the picture
    config/settings.txt          [VR], the game's VR_* keys, GLideN64's and the core's main settings (no paths or tokens)
    config/element-rules.ini     a copy of the game's GLideN64-VR rules file, when there is one
    config/cheats.txt            the enabled cheats
    log.txt                      the agent's log ring
    recording/                   (Record Issue) start.sav: the savestate it starts from
      inputs.jsonl               each controller command the game read: VI from the start, controller,
                                 plugged in, buttons, stick, the exact value (hex)
      vr-input.jsonl             the head pose at each VI the game read its controllers (for reference)
      info.json                  the game, length, counts, why it stopped by itself
      frames/NNNNNN.jpg          its pictures one by one (the left eye in VR, else RMG's window)
      frames/frames.jsonl        one line per picture: number, file, seconds, commands played before it
      frames/info.json           how they were drawn (count, complete, drift)
    pins/frame-NNNNNN.png        a recording frame with its pins drawn on it
```

Names go through `SanitizeFileName` (no reserved characters, no trailing dots, Windows device
names prefixed, UTF-8 kept whole). `list_reports` and the window rewrite index.md when it no
longer matches the folders (a report deleted by hand).

## How a capture runs (`IssueReport::CaptureReport`, a worker thread)

1. Holds the emulation-thread tick (`EmuThread::Acquire`, reference counted with the server), so
   reports work with the MCP server off. Enters the server's `CallGate` as "issue_report" (5 s),
   so a report and an agent call never both step frames; `create_report` already holds it.
2. Refuses during netplay, at a debugger stop and when emulation is stuck.
3. Reads the speed, remembers whether the game was paused, pauses, and saves `state.sav`
   (paused, the core steps to the next drawn frame).
4. In a VR session with an immersive picture: `VRAgent_CaptureEx(1, VRAGENT_CAPTURE_DRAW_MAP)`,
   then frame steps (at most 8) until GLideN64 says the map is done: the captured frame's picture
   was presented. The eye pictures are read then (`Agent_ReadEye`, checked against the map's
   frame id), so the picture and the map are the same frame. `frames_to_picture` counts the
   steps since `state.sav`.
5. On the virtual screen (menus, title screens) or outside VR: no draw map, with a warning; the
   eye pictures, or RMG's window picture.
6. Facts (mode, headset, eye size, tracking, head pose, the N64 picture, the draw map, CPU
   emulator, speed, RMG's version, element rules, internal resolution, multisampling), then the
   files into `.pending/<stamp>/`.

`SaveReport` moves the pending folder to its place, resolves the pins again (`ResolvePin`),
writes pins/<n>.txt, the marked pictures (`DrawPins`: rings, boxes, a 3x5 digit font),
report.json, report.md and index.md. A saved report opened again (Add Notes and Pins) is
rewritten in place and loses *needs notes*.

## Recordings (R2)

**What is recorded.** The core calls an input hook (`Agent_SetInputHook`, in
`input_plugin_compat.c`) on each controller command of the game, after the input plugin, the VR
controllers and the agent's controller are merged: the value it passes is what the game reads.
The hook gets the port, the value, whether a controller is plugged in, the VI count, and the
savestate load and save counts; it may replace the value and the plugged-in flag. So a recording
replays gamepads, VR controllers and `press_input` alike, without a movie file.

**Recording** (`IssueReport/InputRecorder`, from DolphinXR):
- Start (a worker thread): holds the emulation-thread tick, pauses, saves `recording/start.sav`
  into a new pending report folder, records from that savestate on, resumes. In a VR session the
  headset says so.
- Each controller command is kept with its VI since the start. The head pose is kept at each VI
  the game reads its controllers (about once a game frame), for reference.
- Up to 60 s of game time; a savestate loaded meanwhile (or a reset) stops it. A recording that
  stopped by itself waits for Stop; the headset says why.
- Stop writes `inputs.jsonl`, `vr-input.jsonl` and `info.json`; the capture then goes into the
  same folder, so the report holds the recording.

**Playback:** loads `start.sav`, then gives the n-th command of each controller after the load
the n-th recorded one, and pauses at the end. It follows the recording exactly when the game
reads its controllers as recorded; each command's VI says whether it did (the drift, in VIs). The
head stays live.

**Frames** (`IssueReport/RecordingFrames`): the recording is played again from `start.sav` at
normal speed, and each new picture is saved:
- in VR the left eye, when the compositor got a picture; `Agent_ReadEyeScaled` scales it on the
  GPU (halving blits) to at most 640 wide before the readback;
- otherwise RMG's window at the video plugin's swap;
- a picture counts when it differs from the last one kept (at least 64 pixels by more than 24
  levels in a channel; the first one once the game drew a frame after the load). GLideN64
  presents at each VI, so a 30 fps game shows each picture twice; a game may also draw a picture
  over several display lists and show it at a VI without one, and some pictures have no display
  list at all: the CPU writes them into RDRAM (Rayman 2's level transitions). Counting the
  `frames` changes missed those. Rayman 2 gives about 45 pictures a second in play (small
  animations count), Super Mario 64 30;
- JPEG at quality 50 through Qt (an 8-entry queue to a writer thread), about 40 KB a picture at
  640 wide; frames.jsonl lists them;
- then the report's `state.sav` is loaded again and stepped to its picture.

`play_report frame=N` (and the window's pins) number the pictures the same way, so playing to
frame N pauses on the same picture as `frames/N.jpg`.

## GLideN64's draw map (`VRAgentApi.h` version 2)

New exports: `VRAgent_CaptureEx(frames, flags)`, `VRAgent_GetDrawMap(eye, info, cells, count)`,
`VRAgent_Notice(text, ms)`.

- In an immersive frame each eye's walk of the display lists renders into GLideN64's frame
  buffer, which `Presenter::_presentImmersive` stretches over the eye image. A cell of that buffer
  is a cell of the eye picture.
- After each draw of the captured picture (`GraphicsDrawer` and `TexrectDrawer`'s draw sites call
  `afterDraw`), the frame buffer (resolved first when multisampled) is blitted with nearest
  sampling into a target the size of the map and read back; the cells whose colour changed get
  the draw's index + 1. The left walk's draws are the recorded ones; the right walk counts its
  draws in the same order (`walkStarted`, `noteDraw`).
- A background drawn back at infinity (`Stereo::_warpBackground`, when the first 3D comes) moves
  every cell of the picture: `Agent::backgroundWarped` gives each cell the draw found where the
  warp takes its colour from (inside the background's window; around it the edge or row it
  continues, as `VRBackgroundFragment` does; no draw in the Black mode), then reads the warped
  picture back as the one the next draw is compared with. Before, the warp's changes went to the
  first 3D draw: a pin on the area around a title screen named Mario Kart 64's logo.
- Size: the N64 picture's size x2, at most 640 wide (cells of about half an N64 pixel; 640x480 for
  a 320x240 picture).
- Cost, measured on Super Mario 64 (Bob-omb Battlefield, about 800 draws, simulated headset): one
  readback per draw and eye, 754-781 ms for the frame (2.3 s before the comparison became one
  pass of 32-bit compares on the mapped buffer). The headset keeps the last picture meanwhile.
  The whole report takes 2.6-2.8 s (the PNGs, the savestate).
- Limits (also in drawmap.txt): a draw that leaves a cell's colour unchanged is not seen there;
  details thinner than a cell can be missed; nothing is mapped when the whole picture is on the
  virtual screen (menus, title screens) or outside VR. Elements placed on the screen inside an
  immersive picture (Super Mario 64's HUD) are mapped.

## The window (`UserInterface/Dialog/IssueReport/`)

- **Report tab:** New Capture and its status (with what could not be captured); the picture list
  (Left eye, Right eye, or RMG's window); the picture: click = pin, drag = box, click a pin =
  select (its draw is tinted from the map, `GetDrawMask`), right click = remove, Left/Right =
  the other eye; Title, Where, What is wrong, What I expected; the pins table (#, the draw and
  eye, the note; the draw's line and element as its tooltip); Save, Save and Resume, Discard,
  Open Folder.
- **Record** (R2): Record / Stop Recording (with its seconds). Stop, New Capture, or the hotkey,
  stops it and captures the report into the recording's folder; a recording started here that
  stops by itself (the limit, a savestate loaded) is captured at once. Then its frames are drawn:
  the game plays the recording again, the timeline fills, and Save waits until the game is back
  at the report's picture (Stop ends the drawing early; the frames drawn stay).
- **The timeline** (R2): the recording's frames, then the report's pictures (each eye).
  `|< << < slider > >> >|`, and on the picture Left/Right (one), Page Up/Down (10), Home/End.
  The picture list has "Recording, frame by frame (N frames)", back to the frame shown last. A
  pin on a frame keeps its frame number: no draw (the map is the report picture's), saved drawn
  on the frame in `pins/frame-N.png`. A report opened later shows its frames, or Draw Frames
  when they were not drawn (the hotkey in the headset), with the report's game running.
- **Saved Reports tab:**
  - Columns Made, Status ("open, needs notes", "fix ready" in bold; the last history entry as
    its tooltip), Game, Where, Title, Build. The tab's title counts the reports that need notes
    or confirming ("Saved Reports (1 need notes, 2 to confirm)").
  - Show: All, Needs notes, To confirm (fix ready), Open, Still there, Confirmed, with counts;
    Refresh.
  - The details: title, game, where, made with which build, what is wrong, expected, the status
    and its history, "Retest with this build", the settings that differ from the report's
    (`CollectSettings`, `DescribeSettingDifferences`), the report's mode and element rules.
  - **Add Notes and Pins** (or a double-click): the saved report in the Report tab
    (`LoadCapture`: its pictures, draws and maps), Save Changes.
  - **Load State:** the report's savestate, stepped to its picture, paused
    (`LoadReportState`). When another game or none runs, the report's game is found in the ROM
    browser by MD5 and started (after asking before stopping another game); the state loads once
    it has run 2 s. RMG started with a ROM on its command line has no ROM list until that game
    ends: the details then say to start the game first.
  - **Play Recording** (R2): the report's recording from its start savestate, as it was played;
    the game pauses at its end and the list's status says how it went (the commands played and
    the drift). Stop Playback gives the controllers back. Starts the report's game as Load State
    does.
  - **Fixed** (confirmed), **Still There...** (with a note), Open report.md, Open Folder, Open
    Reports Folder.
  - **Delete Report...** (the list's right click menu, or Del in the list): after a question
    naming the report and its folder, the folder goes to the Recycle Bin (`QFile::moveToTrash`;
    the trash elsewhere), and the game's folder too once it has no report left; index.md is
    rewritten. A report open in the Report tab is closed there. The next report gets the
    selection, so Del goes on down the list.
- Captures, loads, recording starts and playbacks run on the window's thread (they wait for RMG's
  UI thread, which must not block); the frames are drawn on a second one. The destructor stops
  the drawing, joins both and discards a capture that was not saved.

## Agent tools (`Agent/Tools/ReportTools.cpp`)

- `list_reports` (game and status filters, "needs notes"; numbered newest first).
- `get_report`: report.md and the pictures (`pins=false`: as captured).
- `load_report`: the savestate stepped to the picture, `pose=true` first sets the agent's head to
  the report's; lists the settings and rules file that differ; makes the report's capture the
  agent's last capture, so its `e<n>` and `f0#<i>` work with `get_draw`, `set_preview` and
  `set_element_rule`; returns a screenshot.
- `create_report`: title, where, what_wrong, expected, pins (`u`, `v`, a box's `u2`, `v2`, `eye`,
  `note`; `frame` puts it on a recording frame), `needs_notes`; `recording=true` stops the
  recording and saves it in the report, then draws its frames (`frames=false`: later).
- `record_report` (R2): start, cancel, status (also a playback's progress).
- `play_report` (R2): plays a report's recording from its start savestate to its end (`wait`,
  `pause_at_end`, `timeout_s`) and says the drift; `frame=N` stops on the recording's picture N
  instead (the playback goes on with `advance_frames`).
- `render_report_frames` (R2): draws the frames again (`max_width`, `quality`), then the pins on
  frames, report.md.
- `set_report_status`: open, fix ready, confirmed, still there, with a note (the history keeps the
  date and build).

The server's instructions tell the agent to start from `list_reports` / `get_report` when the
user mentions a report, and to set "fix ready" naming the change after a fix.

## Verified (2026-12-16, my isolated RMG on port 7365, simulated headset, Super Mario 64 slot 0)

- `create_report` with five pins: Mario's model (e25), the Bob-omb Buddy (e54), the HUD's star
  (e68, a texrect), a box on the floating island; `set_preview isolate` on the pinned draws shows
  exactly Mario, the Bob-omb Buddy and the star in both eyes. The draw map over the picture lines
  up (rows top to bottom). The marked pictures show the rings and the box.
- `load_report` gives the report's pictures pixel for pixel (both eyes, `frames_to_picture` 3).
- The window through UI Automation: System > Issue Report captures (paused), a click pins Mario
  (the tint covers his draw), Save; Saved Reports: the needs-notes row and the tab's count, Add
  Notes and Pins then Save Changes (needs notes cleared), Fixed, Still There... with its note,
  Load State with the game running, and with the game stopped (SM64 booted from the ROM browser
  by MD5, the state loaded: the report's picture pixel for pixel).
- Delete Report (UI Automation, a right click and Del posted to my window): No keeps the folder;
  Yes moves it to the Recycle Bin, removes the emptied game folder, drops it from index.md, and
  selects the next report; deleting the report open in the Report tab clears that tab.
- With the MCP server off (the port closed), the window's capture has the draw map and saves.
- `agent_check.py --vr --reports` 34 passed; `--memory --debug` 36 passed.

In the user's headset (2026-12-16, Rayman 2): F6 saved three reports at once ("Issue at 01:56",
needs notes) and the game went on; the user added notes and pins later in Saved Reports, and
each pin named its draw (Murphy's eyes, the lum: texrects after the 3D, then on the virtual
screen; the dialogue's letters: scene triangles). `load_report` into the user's running game gave
the report's picture.

## Verified, R2 (2026-12-16, my isolated RMG on port 7365, Super Mario 64 slot 0)

- The agent: `record_report`, `press_input`, `create_report recording=true` (12.9 s, 1556
  commands, 389 frames of the window, drift 0); `play_report` played 1556 of 1556 commands at
  their VIs and its end picture equals the report's; `play_report frame=20` pauses on the same
  picture as `frames/000020.jpg`. In the simulated headset: 88 left-eye frames (640x689, about
  39 KB each), drift 0, `play_report frame=10` gives frame 10's picture.
- A savestate loaded while recording stops it ("stopped by itself"), and the report says where;
  cancel removes the pending folder.
- The window through UI Automation, outside VR and in the simulated headset: Record, the agent's
  `press_input`, Stop Recording: the capture, then 192 frames (143 left-eye frames in VR) drawn
  while Save waits; the timeline's buttons; a pin on frame 10 (`pins/frame-000010.png` drawn on
  Mario) and one on the right eye (its draw found); Save; Saved Reports > Play Recording: 768 of
  768 (572 of 572 in VR) commands played exactly as recorded, Stop Playback while it plays.
- `agent_check.py --vr --reports` 40 passed (the recording checks: record, create with frames and
  a pin on frame 5, list, play to the end, play to frame 5); outside VR, `--reports` 31 passed.
- The user's report "Level transition" (Rayman 2, Shift+F6 in the headset): the effect when
  entering or leaving a level showed only in the right eye, and its frames missed it. The game
  writes those pictures with the CPU (about 4.5 s without a display list); GLideN64 draws RDRAM
  into the frame buffer (`RDRAMtoColorBuffer::copyFromRDRAM`), which holds the right eye's walk,
  while the left eye kept its stereo copy of the last 3D frame. Now `copyFromRDRAM` tells the
  presenter (`Presenter::noteCpuPicture`) and both eyes show the buffer until the game draws a
  colour image there again. In normal play nothing calls it (0 calls in 2 s of play; 272 in the
  transition). Drawn again on my copy: 404 frames over 11.5 s, the dissolve included (25-30
  frames a half second), the black seconds after it one frame.

## Limits

- Pins on a picture shown on the virtual screen, and outside VR, keep their place only (no map
  there).
- A capture freezes the headset's picture for the map's frame (under a second for about 800
  draws).
- `load_report` and Load State need the report's game (same MD5); the agent starts it with
  `boot_game`.
- A recording replays the controllers, not the head: a game that reads back its own picture
  (GLideN64's copies to RDRAM) sees the head-dependent picture in VR and may drift; the drift says
  so. The frames are what the replay shows, from the live head.
- Drawing the frames takes the game over for about the recording's length.
