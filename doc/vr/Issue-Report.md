# Issue reports (System > Issue Report)

The user reports a visual issue of the running game in one folder: a savestate, the picture each
eye saw, the spot pinned on it, the draw on top there and its element, the settings and the log.
The agent reads the folder with its report tools and fixes the issue from it (an element rule, a
VR setting, a culling code). It is a port of DolphinXR's Issue Report (`docs/VR/Issue-Report.md`
there), made because most of the time went to finding *which* element was wrong, in which scene,
with which settings.

Plan: `C:\Users\Christophe\.claude\plans\this-repertory-is-for-cached-gosling.md`.

- **R1 (this version):** reports, the window, GLideN64's draw map, the agent tools.
- R2: Record (inputs from a savestate), playback, the recording frame by frame.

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
- The agent's `create_report` does the same as the window, with the notes and pins as arguments.

The hotkey is an action of its own (`action_IssueReport_Hotkey`, added to the main window once,
as the volume hotkeys), so a click on the menu entry always opens the window, even in a VR
session. Like RMG's other hotkeys it works while RMG's window is the active window.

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
  - **Fixed** (confirmed), **Still There...** (with a note), Open report.md, Open Folder, Open
    Reports Folder.
  - **Delete Report...** (the list's right click menu, or Del in the list): after a question
    naming the report and its folder, the folder goes to the Recycle Bin (`QFile::moveToTrash`;
    the trash elsewhere), and the game's folder too once it has no report left; index.md is
    rewritten. A report open in the Report tab is closed there. The next report gets the
    selection, so Del goes on down the list.
- Captures and loads run on the window's thread (they wait for RMG's UI thread, which must not
  block); the destructor joins it and discards a capture that was not saved.

## Agent tools (`Agent/Tools/ReportTools.cpp`)

- `list_reports` (game and status filters, "needs notes"; numbered newest first).
- `get_report`: report.md and the pictures (`pins=false`: as captured).
- `load_report`: the savestate stepped to the picture, `pose=true` first sets the agent's head to
  the report's; lists the settings and rules file that differ; makes the report's capture the
  agent's last capture, so its `e<n>` and `f0#<i>` work with `get_draw`, `set_preview` and
  `set_element_rule`; returns a screenshot.
- `create_report`: title, where, what_wrong, expected, pins (`u`, `v`, a box's `u2`, `v2`, `eye`,
  `note`), `needs_notes`.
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

## Limits

- Pins on a picture shown on the virtual screen, and outside VR, keep their place only (no map
  there).
- A capture freezes the headset's picture for the map's frame (under a second for about 800
  draws).
- `load_report` and Load State need the report's game (same MD5); the agent starts it with
  `boot_game`.
