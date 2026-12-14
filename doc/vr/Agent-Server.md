# Agent Server (MCP)

RMG-VR can run an embedded MCP server, so that an AI agent (Claude Code or any MCP client) can
help the user make N64 games comfortable in VR. It is a port of DolphinXR's Agent Server
(`Source/Core/Core/AgentServer`, `docs/VR/Agent-Server.md` there). No model or key ships with
it: the user's own agent connects to it. The server is off by default.

Milestones:
- **A1 (this version):** the server, emulation control, screenshots of RMG's window, the log.
- A2: VR settings, the agent's head and hands, the VR controllers and the N64 controller,
  screenshots of each eye.
- A3: GLideN64 draw captures, previews and element rules.
- A4: RDRAM reads and writes, memory search, GameShark codes.
- A5: debugger work (breakpoints, traces), designed after A4.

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

## Tools (A1)

| Group | Tools |
|---|---|
| Emulation | `get_status` (anytime: state, ROM name and MD5, speed, VR session state, VI and frame counters, the ROM started last, the running call), `cancel_tool` (anytime), `pause`, `resume`, `advance_frames`, `set_speed` (turbo: the speed limiter off; speed factor) |
| Savestates | `save_state` / `load_state` / `list_states`. Labels go to `<save state directory>/agent/<MD5>-<label>.st`. The user's slots 0-9 are loaded on request and written only with `overwrite_user_slot=true`. |
| Lifecycle | `boot_game` (a path, or the ROM started last), `stop_game` (anytime), `restart_game`, `reset_game` (soft, or `hard=true`), `quit_rmg` (anytime). No confirmation dialogs. |
| Screenshot | `screenshot` (anytime: the picture in RMG's window as PNG, `max_width`, `advance`) |
| Log | `read_log` (anytime: what RMG's log window gets, plus the server's own `[Agent]` lines; `regex`, `level`, `since_seq`, `max_lines`) |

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
  mupen64plus-core src/agent/  the tick, the counters, Agent_ReadScreen (api/m64p_agent.h)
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

## Checks

`tools/vr/agent_check.py` (standard library) runs against a running RMG:
- the protocol: the legacy flow, the modern era with `server/discover`, -32020 header
  mismatches, -32022, 404 and 405, foreign `Origin` and `Host` (403), the token (`--token`), the
  unknown-argument note, parallel `get_status` calls;
- with `--game`: screenshots running and paused (`--out DIR` keeps them), `pause` and
  `advance_frames`, parallel gated calls, a call refused during `advance_frames frames=600`, then
  `cancel_tool`, and the agent savestate `agent-check` (saved, listed, loaded; a user slot
  refused).
