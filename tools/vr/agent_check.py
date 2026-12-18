#!/usr/bin/env python3
"""Checks RMG-VR's Agent Server (MCP) against a running RMG. Standard library only.

    python tools/vr/agent_check.py [--port 7364] [--token TOKEN] [--game] [--out DIR]

    python tools/vr/agent_check.py --vr [--out DIR]

Without --game: the protocol (both eras, header checks, errors), the security checks and the
tools that need no game. With --game (a game must run): pause, frame steps, screenshots,
parallel calls, a call refused while another runs emulation, cancel_tool, and the agent
savestate "agent-check" (written and loaded). The game is left paused or running as it was.
With --vr (implies --game; a VR session must show pictures, the simulated headset will do):
eye screenshots, the agent's head pose and VR controls, recenter, VR settings changed in
memory and put back (nothing is saved), the draw capture, a preview and an element rule set
(also with a depth compare filter) and discarded (nothing is saved; needs RMG-VR's GLideN64 and a
game frame with 3D), and N64
controller input (press_input moves the game: load a savestate afterwards). With --memory
(implies --game): RDRAM reads (osMemSize at 80000318, through KSEG0, KSEG1 and physical
addresses), writes, dumps, a pointer path, watch_memory, cheat_search, a temporary code and
test_memory_write. They write only libultra's NMI buffer (80000358), while paused or through
codes that put it back, and test_memory_write loads "agent-check" again. With --debug (implies
--game; RMG-VR's core is built with the debugger): profile_functions, disassemble and
trace_function on a function the game calls every frame, a breakpoint there (registers, steps,
call stack, savestates refused, a stop after its return), a watchpoint and trace_memory on a
counter the game writes every frame (found with cheat_search), break_now, test_patches with the
function unchanged and with an infinite loop (each run loads "agent-check"; nothing stays), and
measure_frame_rate; the CPU emulator is back to the game's at the end. With --reports (implies
--game): create_report with a point and a box pin (the files, the pins' draws in a VR session's
immersive picture), list_reports, get_report, set_report_status twice, and load_report, whose
picture must equal the report's; then record_report with press_input, create_report recording=true
(its frames drawn, a pin on frame 5), play_report to the end (every command at its VI) and to
frame 5. The reports are deleted at the end (they load their savestates: the game is back a few
seconds). With --menu (implies --game; a VR session with RMG-VR's menu): vr_menu opens the menu
(the VR controllers kept from the game) and reads its image, opens each tab (Main, VR, Graphics,
Elements, Controllers, Savestates: the image shows it chosen), lists the mapping settings (Map*,
LeftHanded), starts binding N64 A in the Controllers tab and cancels it with the menu's toggle
(MapA unchanged, the menu open), lists GLideN64's graphics settings and changes the anisotropic
filtering and back (set_graphics_setting: applied, not saved), points an agent hand at the canvas
and clicks the Elements tab, scrolls the list, toggles the menu with its stick click, and picks on
the game above the panel; then it closes the menu (open again if it was) and gives the aim back. It
changes no rule or saved setting. --out DIR writes the screenshots there.
"""

import argparse
import base64
import http.client
import json
import os
import re
import shutil
import sys
import threading
import time
import zlib

MODERN = "2026-07-28"
LEGACY = "2025-06-18"
META_VERSION = "io.modelcontextprotocol/protocolVersion"


class Client:
    def __init__(self, port, token):
        self.port = port
        self.token = token
        self.next_id = 1
        self.lock = threading.Lock()

    def new_id(self):
        with self.lock:
            self.next_id += 1
            return self.next_id

    def request(self, body=None, headers=None, method="POST", path="/mcp", token=True, timeout=120):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=timeout)
        all_headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream"}
        if token and self.token:
            all_headers["Authorization"] = "Bearer " + self.token
        all_headers.update(headers or {})
        data = json.dumps(body).encode() if isinstance(body, (dict, list)) else (body or b"")
        connection.request(method, path, body=data, headers=all_headers)
        response = connection.getresponse()
        raw = response.read()
        connection.close()
        try:
            payload = json.loads(raw) if raw else None
        except ValueError:
            payload = raw.decode(errors="replace")
        return response.status, payload

    def legacy(self, method, params=None, notification=False, headers=None, **kwargs):
        body = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            body["params"] = params
        if not notification:
            body["id"] = self.new_id()
        return self.request(body, headers={"MCP-Protocol-Version": LEGACY, **(headers or {})}, **kwargs)

    def modern(self, method, params=None, headers=None, version=MODERN, **kwargs):
        params = dict(params or {})
        params["_meta"] = {META_VERSION: version}
        body = {"jsonrpc": "2.0", "id": self.new_id(), "method": method, "params": params}
        all_headers = {"MCP-Protocol-Version": version, "Mcp-Method": method}
        if method == "tools/call":
            all_headers["Mcp-Name"] = params["name"]
        all_headers.update(headers or {})
        return self.request(body, headers=all_headers, **kwargs)

    def call(self, tool, arguments=None, timeout=120):
        """tools/call (legacy era): (is_error, text, result)."""
        status, payload = self.legacy("tools/call", {"name": tool, "arguments": arguments or {}}, timeout=timeout)
        if status != 200 or not isinstance(payload, dict) or "result" not in payload:
            raise AssertionError(f"{tool}: HTTP {status} {payload}")
        result = payload["result"]
        text = "\n".join(block["text"] for block in result.get("content", []) if block.get("type") == "text")
        return bool(result.get("isError")), text, result


class Checks:
    def __init__(self):
        self.failed = 0
        self.passed = 0

    def run(self, name, function):
        try:
            detail = function()
            self.passed += 1
            print(f"PASS {name}" + (f": {detail}" if detail else ""))
        except Exception as error:  # report every failure, keep going
            self.failed += 1
            print(f"FAIL {name}: {error}")


def expect(condition, message):
    if not condition:
        raise AssertionError(message)


def short(text, length=160):
    text = " ".join(text.split())
    return text if len(text) <= length else text[: length - 3] + "..."


def protocol_checks(client, checks):
    def legacy_flow():
        status, payload = client.legacy("initialize", {"protocolVersion": LEGACY, "capabilities": {},
                                                       "clientInfo": {"name": "agent_check", "version": "1"}})
        expect(status == 200, f"initialize: HTTP {status}")
        result = payload["result"]
        expect(result["protocolVersion"] == LEGACY, f"version {result['protocolVersion']}")
        expect(result["serverInfo"]["name"] == "rmg-vr", f"server {result['serverInfo']}")
        expect("RMG" in result.get("instructions", ""), "no instructions")
        status, _ = client.legacy("notifications/initialized", notification=True)
        expect(status == 202, f"notifications/initialized: HTTP {status}")
        status, payload = client.legacy("tools/list")
        names = [tool["name"] for tool in payload["result"]["tools"]]
        for name in ("get_status", "read_log", "cancel_tool", "pause", "resume", "advance_frames", "save_state",
                     "load_state", "list_states", "set_speed", "screenshot", "boot_game", "stop_game",
                     "restart_game", "reset_game", "quit_rmg"):
            expect(name in names, f"tools/list lacks {name}")
        return f"server {result['serverInfo']['version']}, {len(names)} tools"

    def modern_discover():
        status, payload = client.modern("server/discover")
        expect(status == 200, f"HTTP {status} {payload}")
        result = payload["result"]
        expect(MODERN in result["supportedVersions"], f"versions {result['supportedVersions']}")
        expect(result.get("resultType") == "complete", "no resultType")
        status, payload = client.modern("tools/call", {"name": "get_status", "arguments": {}})
        expect(status == 200 and "result" in payload, f"tools/call: HTTP {status} {payload}")
        return f"versions {result['supportedVersions']}"

    def header_mismatch():
        status, payload = client.modern("server/discover", headers={"Mcp-Method": "tools/list"})
        expect(status == 400 and payload["error"]["code"] == -32020, f"Mcp-Method: HTTP {status} {payload}")
        status, payload = client.modern("tools/call", {"name": "get_status", "arguments": {}},
                                        headers={"Mcp-Name": "read_log"})
        expect(status == 400 and payload["error"]["code"] == -32020, f"Mcp-Name: HTTP {status} {payload}")

    def unsupported_version():
        status, payload = client.modern("server/discover", version="2099-01-01")
        expect(status == 400 and payload["error"]["code"] == -32022, f"HTTP {status} {payload}")
        expect("supported" in payload["error"].get("data", {}), "no data.supported")

    def unknown_method():
        status, payload = client.modern("no/such/method")
        expect(status == 404 and payload["error"]["code"] == -32601, f"HTTP {status} {payload}")

    def wrong_path_and_method():
        status, _ = client.request({}, path="/other")
        expect(status == 404, f"other path: HTTP {status}")
        status, _ = client.request(None, method="GET")
        expect(status == 405, f"GET: HTTP {status}")

    def foreign_origin_and_host():
        status, _ = client.legacy("ping", headers={"Origin": "https://example.com"})
        expect(status == 403, f"Origin: HTTP {status}")
        status, _ = client.legacy("ping", headers={"Origin": "http://localhost:3000"})
        expect(status == 200, f"loopback Origin: HTTP {status}")
        status, _ = client.legacy("ping", headers={"Host": "example.com"})
        expect(status == 403, f"Host: HTTP {status}")

    def token():
        status, _ = client.legacy("ping", token=False)
        if client.token:
            expect(status == 401, f"no token: HTTP {status}")
            status, _ = client.legacy("ping")
            expect(status == 200, f"token: HTTP {status}")
            return "token required"
        expect(status == 200, f"HTTP {status}")
        return "no token set in RMG (pass --token to check one)"

    def unknown_argument():
        error, text, _ = client.call("get_status", {"bogus": 1})
        expect(not error and "ignored unknown argument(s): bogus" in text, short(text))

    def status_and_log():
        error, text, result = client.call("get_status")
        expect(not error, short(text))
        expect("structuredContent" in result, "no structuredContent")
        error, log, _ = client.call("read_log", {"regex": r"\[Agent\]", "max_lines": 5})
        expect(not error and "[Agent]" in log, short(log))
        return short(text.splitlines()[0])

    def parallel_anytime():
        results = []
        threads = [threading.Thread(target=lambda: results.append(client.call("get_status"))) for _ in range(4)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        expect(len(results) == 4 and not any(error for error, _, _ in results), "a parallel get_status failed")

    for name, function in (("legacy initialize, tools/list", legacy_flow),
                           ("modern server/discover, tools/call", modern_discover),
                           ("header mismatch -32020", header_mismatch),
                           ("unsupported version -32022", unsupported_version),
                           ("unknown method 404", unknown_method),
                           ("wrong path 404, GET 405", wrong_path_and_method),
                           ("foreign Origin and Host 403", foreign_origin_and_host),
                           ("bearer token", token),
                           ("unknown argument note", unknown_argument),
                           ("get_status, read_log", status_and_log),
                           ("parallel anytime calls", parallel_anytime)):
        checks.run(name, function)


def save_png(out_dir, name, result):
    images = [block for block in result.get("content", []) if block.get("type") == "image"]
    expect(images and images[0].get("mimeType") == "image/png", "no PNG image")
    data = base64.b64decode(images[0]["data"])
    expect(data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG")
    width = int.from_bytes(data[16:20], "big")
    height = int.from_bytes(data[20:24], "big")
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
        with open(os.path.join(out_dir, name), "wb") as file:
            file.write(data)
    return width, height


def game_checks(client, checks, out_dir):
    error, text, result = client.call("get_status")
    structured = result.get("structuredContent", {})
    if not structured.get("running"):
        print("SKIP game checks: no game is running")
        return
    was_paused = structured.get("paused")

    def screenshot_running():
        if was_paused:
            client.call("resume")
        error, text, result = client.call("screenshot", {"max_width": 640})
        expect(not error, short(text))
        width, height = save_png(out_dir, "running.png", result)
        # in a VR session both eyes side by side, 8 pixels apart
        expect(width <= (2 * 640 + 8 if "eyes" in text else 640), f"width {width}")
        return f"{width}x{height}"

    def pause_and_step():
        error, text, _ = client.call("pause")
        expect(not error and "paused" in text, short(text))
        frames_before = client.call("get_status")[2]["structuredContent"]["frames"]
        error, text, _ = client.call("advance_frames", {"frames": 3})
        expect(not error and "Advanced 3 frame(s)" in text, short(text))
        status = client.call("get_status")[2]["structuredContent"]
        expect(status["paused"], "not paused after the steps")
        expect(status["frames"] >= frames_before + 3, f"frames {frames_before} -> {status['frames']}")
        return f"frames {frames_before} -> {status['frames']}"

    def screenshot_paused():
        error, text, result = client.call("screenshot", {"max_width": 320})
        expect(not error, short(text))
        first = save_png(out_dir, "paused-1.png", result)
        error, text, result = client.call("screenshot", {"max_width": 320})
        second = save_png(out_dir, "paused-2.png", result)
        expect(first == second, f"sizes {first} {second}")
        return f"{first[0]}x{first[1]}"

    def parallel_gated():
        results = []
        calls = [("list_states", {}), ("pause", {}), ("list_states", {})]
        threads = [threading.Thread(target=lambda c=c: results.append(client.call(*c))) for c in calls]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        expect(len(results) == 3 and not any(error for error, _, _ in results),
               "; ".join(short(text) for error, text, _ in results if error))

    def refused_then_cancelled():
        outcome = {}

        def long_call():
            start = time.monotonic()
            outcome["result"] = client.call("advance_frames", {"frames": 600})
            outcome["seconds"] = time.monotonic() - start

        thread = threading.Thread(target=long_call)
        thread.start()
        time.sleep(0.7)
        error, text, _ = client.call("pause")
        expect(error and "advance_frames" in text, f"pause during advance_frames: {short(text)}")
        status = client.call("get_status")[2]["structuredContent"]
        expect(status.get("running_call", {}).get("tool") == "advance_frames", f"running_call {status}")
        cancel_time = time.monotonic()
        error, text, _ = client.call("cancel_tool")
        expect(not error and "advance_frames" in text, short(text))
        thread.join(15)
        expect(not thread.is_alive(), "advance_frames did not end after cancel_tool")
        error, text, _ = outcome["result"]
        expect("cancelled" in text, short(text))
        return f"ended {time.monotonic() - cancel_time:.2f} s after cancel_tool; {short(text, 90)}"

    def savestates():
        error, text, _ = client.call("save_state", {"label": "agent-check"})
        expect(not error and "Saved" in text, short(text))
        error, text, _ = client.call("list_states")
        expect("agent-check" in text, short(text))
        error, text, _ = client.call("load_state", {"label": "agent-check"})
        expect(not error and "Loaded" in text, short(text))
        status = client.call("get_status")[2]["structuredContent"]
        expect(status["paused"], "not paused after the load")
        error, text, _ = client.call("save_state", {"slot": 1})
        expect(error and "belongs to the user" in text, f"user slot: {short(text)}")
        return "saved, listed, loaded; user slot refused"

    def restore():
        if not was_paused:
            error, text, _ = client.call("resume")
            expect(not error, short(text))
        return "left " + ("paused" if was_paused else "running")

    for name, function in (("screenshot while running", screenshot_running),
                           ("pause, advance_frames", pause_and_step),
                           ("screenshots while paused", screenshot_paused),
                           ("parallel gated calls", parallel_gated),
                           ("refusal during advance_frames, cancel_tool", refused_then_cancelled),
                           ("agent savestate", savestates),
                           ("restore the pause state", restore)):
        checks.run(name, function)


def vr_checks(client, checks, out_dir):
    error, text, result = client.call("get_status")
    structured = result.get("structuredContent", {})
    if not structured.get("running") or not 3 <= structured.get("vr_state", -1) <= 5:
        print("SKIP VR checks: no game, or no VR session showing pictures")
        return
    was_paused = structured.get("paused")

    def status_text():
        return client.call("get_status")[1]

    def session_status():
        text = status_text()
        expect("eye images" in text and "Head from home" in text, short(text))
        return short(text.split("\n")[3], 100)

    def eye_screenshots():
        client.call("pause")
        sizes = []
        for eyes, name in (("both", "eyes.png"), ("left", "left.png"), ("right", "right.png"),
                           ("desktop", "desktop.png")):
            error, text, result = client.call("screenshot", {"eyes": eyes, "max_width": 320, "advance": True})
            expect(not error, f"{eyes}: {short(text)}")
            sizes.append(save_png(out_dir, name, result))
        (both, _), (left, height), (right, _) = sizes[0], sizes[1], sizes[2]
        expect(left == right == 320 and both == 2 * 320 + 8, f"widths {sizes}")
        return f"both {both}x{height}, desktop {sizes[3][0]}x{sizes[3][1]}"

    def pose():
        error, text, _ = client.call("set_vr_pose", {"yaw_deg": 30, "pitch_deg": -10})
        expect(not error and "shows it now" in text, short(text))
        status = status_text()
        expect("yaw 30.0, pitch -10.0" in status and "set_vr_pose" in status, short(status))
        error, text, result = client.call("screenshot", {"eyes": "left", "max_width": 320})
        save_png(out_dir, "pose.png", result)
        error, text, _ = client.call("clear_vr_pose")
        expect(not error and "shows it now" in text, short(text))
        expect("(tracked)" in status_text(), "still the agent's head after clear_vr_pose")
        return "set, read back, cleared"

    def recenter():
        error, text, _ = client.call("recenter_vr")
        expect(not error and "Recentred" in text, short(text))

    def settings():
        error, text, _ = client.call("list_vr_settings")
        expect(not error and "UnitsPerMeter" in text and "CameraHeight" in text, short(text))
        error, before, _ = client.call("get_vr_setting", {"key": "ScreenDistance"})
        expect(not error, short(before))
        error, text, _ = client.call("set_vr_setting", {"key": "ScreenDistance", "value": 3.25})
        expect(not error and "-> 3.25" in text, short(text))
        error, text, _ = client.call("get_vr_setting", {"key": "ScreenDistance"})
        expect("3.25" in text, short(text))
        error, text, _ = client.call("set_vr_setting", {"key": "CameraHeight", "value": 0.5, "scope": "game"})
        expect(not error and "-> 0.5" in text, short(text))
        error, text, _ = client.call("set_vr_setting", {"key": "CameraHeight", "value": None, "scope": "game"})
        expect(not error and "-> not set" in text, short(text))
        error, text, _ = client.call("reset_vr_settings")
        expect(not error and "Put back" in text, short(text))
        error, after, _ = client.call("get_vr_setting", {"key": "ScreenDistance"})
        expect(after.replace(" *", "") == before, f"{short(before)} / {short(after)}")
        return "changed, unset, put back"

    def controls():
        error, text, _ = client.call("set_vr_controls", {"left_x": 0.5, "buttons": ["a"]})
        expect(not error and "buttons a" in text and "(0.5, 0)" in text and "unknown argument" not in text, short(text))
        expect("set_vr_controls" in status_text(), "get_status does not show the agent's controls")
        error, text, _ = client.call("clear_vr_controls")
        expect(not error, short(text))

    def elements():
        client.call("pause")
        error, text, _ = client.call("capture_frame", {"frames": 2})
        expect(not error and text.startswith("Capture") and "2 of 2 game frame(s)" in text, short(text))
        if "No draw was placed" in text:
            return "no draws placed (the virtual screen): rules not checked"
        summary = short(text.split("\n")[0], 100)
        error, text, _ = client.call("list_elements", {"all": True, "page_size": 300})
        expect(not error and "\ne1 " in "\n" + text, short(text))
        free = [line.split(" ")[0] for line in text.split("\n") if "no rule" in line and line.startswith("e")]
        expect(free, "every element has a rule")
        error, text, _ = client.call("list_draws", {"element": free[0], "page_size": 3})
        expect(not error and ("f0#" in text or "f1#" in text), short(text))
        draw = text.split("\n")[1].split(" ")[0]
        frame, index = draw[1:].split("#")
        error, text, _ = client.call("get_draw", {"frame": int(frame), "index": int(index)})
        expect(not error and f"element {free[0]}" in text and "Rules for it" in text, short(text))
        depth = "on" if "(depth compare on)" in text else "off"
        expect(f"(depth compare {depth})" in text, short(text))
        error, text, result = client.call("set_preview", {"mode": "isolate", "elements": [free[0]]})
        expect(not error and "shows it now" in text, short(text))
        error, text, result = client.call("screenshot", {"eyes": "left", "max_width": 320})
        save_png(out_dir, "isolate.png", result)
        error, text, _ = client.call("clear_preview")
        expect(not error, short(text))
        error, text, _ = client.call("set_element_rule", {"element": free[0], "placement": "hidden"})
        expect(not error and "-> hidden" in text and "unsaved agent edit" in text, short(text))
        # A depth filter: the element's own depth compare keeps it, the other leaves no draw
        error, text, _ = client.call("set_element_rule",
                                     {"element": free[0], "placement": "hidden", "depth_compare": depth})
        expect(not error and f"depth compare {depth} -> hidden" in text and
               re.search(rf"capture \d+: (e\d+ )*{free[0]}\b", text), short(text))
        other = "off" if depth == "on" else "on"
        error, text, _ = client.call("set_element_rule",
                                     {"element": free[0], "placement": "hidden", "depth_compare": other})
        expect(not error and f"depth compare {other} -> hidden" in text and "no element of capture" in text,
               short(text))
        error, text, _ = client.call("list_element_rules")
        expect(not error and "[unsaved edit]" in text and f"depth compare {other}" in text, short(text))
        error, text, _ = client.call("discard_element_rules")
        expect(not error and "Dropped 1 unsaved" in text, short(text))
        error, text, _ = client.call("list_element_rules")
        expect(not error and "[unsaved edit]" not in text, short(text))
        return summary

    def press_input():
        error, text, _ = client.call("list_input_controls")
        expect(not error and "C-Up" in text, short(text))
        error, text, result = client.call(
            "press_input", {"steps": [{"press": ["A"], "frames": 4}, {"frames": 4}], "max_width": 240})
        expect(not error and "A 4" in text, short(text))
        save_png(out_dir, "press_input.png", result)
        status = client.call("get_status")[2]["structuredContent"]
        expect(status["paused"], "press_input did not leave the game paused")
        return short(text.split("\n")[0], 90)

    def restore():
        error, text, _ = client.call("resume" if not was_paused else "pause")
        expect(not error, short(text))
        return "left " + ("paused" if was_paused else "running")

    for name, function in (("VR session in get_status", session_status),
                           ("eye screenshots", eye_screenshots),
                           ("set_vr_pose, clear_vr_pose", pose),
                           ("recenter_vr", recenter),
                           ("VR settings in memory", settings),
                           ("set_vr_controls, clear_vr_controls", controls),
                           ("capture, preview, element rule discarded", elements),
                           ("press_input", press_input),
                           ("restore the pause state", restore)):
        checks.run(name, function)



def menu_hand(text, hand="right"):
    """(presses, releases, wheel) of a hand in vr_menu's text."""
    match = re.search(rf"^{hand} hand: .*?(\d+) press\(es\), (\d+) release\(s\), wheel (-?[\d.]+)\.", text, re.M)
    expect(match, f"no {hand} hand line: {short(text)}")
    return int(match.group(1)), int(match.group(2)), float(match.group(3))


def menu_checks(client, checks, out_dir):
    error, text, result = client.call("get_status")
    structured = result.get("structuredContent", {})
    if not structured.get("running") or not 3 <= structured.get("vr_state", -1) <= 5:
        print("SKIP VR menu checks: no game, or no VR session showing pictures")
        return
    error, text, _ = client.call("vr_menu")
    if error:
        print(f"SKIP VR menu checks: {short(text)}")
        return
    was_open = text.startswith("VR menu open")

    def menu(arguments=None):
        error, text, result = client.call("vr_menu", arguments or {})
        expect(not error and "unknown argument" not in text, short(text, 300))
        return text, result

    def registered():
        text, _ = menu()
        expect("did not register" not in text, short(text))
        return short(text.split("\n")[0], 80)

    def open_image():
        drawn = int(re.search(r"Panel images drawn: (\d+)", menu()[0]).group(1))
        text, _ = menu({"action": "open"})
        expect("VR menu open" in text and "kept from the game" in text, short(text))
        # the menu draws at every headset frame while it is open
        time.sleep(0.2)
        text, result = menu({"action": "image", "max_width": 768})
        expect(int(re.search(r"Panel images drawn: (\d+)", text).group(1)) > drawn, "no panel image drawn")
        width, height = save_png(out_dir, "menu.png", result)
        expect(width == 768 and height == 540, f"image {width}x{height}")
        return f"{width}x{height}"

    tabs = ("Main", "VR", "Graphics", "Elements", "Controllers", "Savestates")
    tab_x = (15, 65, 105, 179, 253, 336)  # in a 768-wide image, at y 51: the tab bar's buttons, left of their names

    def chosen_tab(result):
        width, height, channels, rows = decode_png(png_images(result)[0])
        # the chosen tab is the brightest blue
        blues = [rows[51][x * channels + 2] for x in tab_x]
        return tabs[blues.index(max(blues))]

    def tab_bar():
        # the hand off every widget, so that no tab shows hovered
        menu({"action": "point", "x": 1300, "y": 1000})
        for name in tabs:
            text, _ = menu({"action": "open", "tab": name})
            expect(f"Opened on the {name} tab." in text, short(text))
            time.sleep(0.2)
            text, result = menu({"action": "image", "max_width": 768})
            shown = chosen_tab(result)
            expect(shown == name, f"tab={name} shows {shown}")
        error, text, _ = client.call("vr_menu", {"action": "open", "tab": "Cheats"})
        expect(error and "tab:" in text, short(text))
        return ", ".join(tabs)

    map_keys = ("MapA", "MapB", "MapZ", "MapL", "MapR", "MapStart", "MapCUp", "MapCDown", "MapCLeft", "MapCRight",
                "MapDUp", "MapDDown", "MapDLeft", "MapDRight", "MapStick", "LeftHanded")

    def setting(key):
        error, text, _ = client.call("get_vr_setting", {"key": key})
        match = re.search(rf"{key} = (.*?) \(default", text)
        expect(not error and match, short(text))
        return match.group(1)

    def mapping_settings():
        error, text, _ = client.call("list_vr_settings", {"scope": "global"})
        expect(not error, short(text))
        missing = [key for key in map_keys if not re.search(rf"^  {key} = ", text, re.M)]
        expect(not missing, f"missing {missing}")
        return f"A = {setting('MapA')}, stick = {setting('MapStick')}, left-handed {setting('LeftHanded')}"

    def capture():
        before = setting("MapA")
        menu({"action": "open", "tab": "Controllers"})
        menu({"action": "point", "x": 803, "y": 900})
        menu({"action": "scroll", "steps": 30})  # to the top
        # A's binding: the menu takes the next VR input pressed
        text, _ = menu({"action": "click", "x": 803, "y": 499})
        text, _ = menu()
        expect("binds N64 A" in text, short(text, 300))
        # the toggle cancels it, and the menu stays open
        menu({"action": "toggle"})
        time.sleep(0.2)
        text, _ = menu()
        expect(text.startswith("VR menu open") and "binds N64" not in text, short(text, 300))
        after = setting("MapA")
        expect(after == before, f"MapA {before} -> {after}")
        return f"MapA {after}, kept"

    def graphics():
        def anisotropy():
            error, text, _ = client.call("list_graphics_settings")
            match = re.search(r"^texture/anisotropy = (\d+) ", text, re.M)
            expect(not error and match, short(text))
            return int(match.group(1))

        before = anisotropy()
        other = 4 if before != 4 else 2
        for value in (other, before):
            error, text, _ = client.call("set_graphics_setting", {"key": "texture/anisotropy", "value": value})
            expect(not error and "not saved" in text and ("restarted" in text or "Paused" in text), short(text))
            expect(anisotropy() == value, f"anisotropy {value} not read back")
        error, text, _ = client.call("set_graphics_setting", {"key": "texture/noSuchKey", "value": 1})
        expect(error, short(text))
        return f"anisotropy {before} -> {other} -> {before}, not saved"

    def click():
        text, _ = menu({"action": "point", "x": 720, "y": 540})
        expect("on the panel at (720, 540)" in text, short(text))
        presses, releases, _ = menu_hand(text)
        # the Elements tab
        text, _ = menu({"action": "click", "x": 416, "y": 116})
        expect("on the panel at (416, 116)" in text, short(text))
        after = menu_hand(text)
        expect(after[0] == presses + 1 and after[1] == releases + 1, f"presses {presses}/{releases} -> {after}")
        return f"{after[0]} press(es)"

    def scroll():
        menu({"action": "point", "x": 349, "y": 628})
        before = menu_hand(menu()[0])[2]
        text, _ = menu({"action": "scroll", "steps": -3})
        after = menu_hand(text)[2]
        expect(after < before, f"wheel {before} -> {after}")
        return f"wheel {before:.1f} -> {after:.1f}"

    def toggle():
        text, _ = menu({"action": "toggle"})
        expect("VR menu closed" in text, short(text))
        text, _ = menu({"action": "toggle"})
        expect("VR menu open" in text, short(text))

    def pick():
        text, _ = menu({"action": "pick"})
        expect("A pick is armed" in text, short(text))
        picks = int(m.group(1)) if (m := re.search(r" (\d+) pick\(s\)", text)) else 0
        # off the panel, above it: the game's picture
        text, _ = menu({"action": "aim", "yaw_deg": -5, "pitch_deg": 38})
        expect("the right hand's beam picks" in text, short(text))
        text, _ = menu({"action": "trigger"})
        m = re.search(r" (\d+) pick\(s\), the last at \(([\d.]+), ([\d.]+)\)", text)
        expect(m and int(m.group(1)) == picks + 1, short(text))
        expect("A pick is armed" not in text, "the pick is still armed")
        time.sleep(0.5)   # the list comes with the next game picture
        text, result = menu({"action": "image", "max_width": 768})
        save_png(out_dir, "menu_pick.png", result)
        return f"at ({m.group(2)}, {m.group(3)})" + ("" if "outside" not in text else " (outside the picture)")

    def close():
        text, _ = menu({"action": "close"})
        expect("VR menu closed" in text and "kept from the game" not in text, short(text))
        text, _ = menu({"action": "release"})
        expect("The tracked aim" in text and "The aim is the agent's" not in text, short(text))
        if was_open:
            menu({"action": "open"})
        return "left " + ("open" if was_open else "closed")

    for name, function in (("vr_menu registered", registered),
                           ("open, the panel's image", open_image),
                           ("the tabs", tab_bar),
                           ("the mapping settings", mapping_settings),
                           ("a binding started, cancelled", capture),
                           ("GLideN64's graphics settings", graphics),
                           ("point and click", click),
                           ("scroll", scroll),
                           ("the stick click toggles", toggle),
                           ("a pick on the game", pick),
                           ("close, aim released", close)):
        checks.run(name, function)

SCRATCH = 0x80000358  # the last word of libultra's osAppNMIBuffer: games read it at boot only


def structured_of(result):
    return result.get("structuredContent", {})


def memory_checks(client, checks, out_dir):
    error, text, result = client.call("get_status")
    structured = structured_of(result)
    if not structured.get("running"):
        print("SKIP memory checks: no game is running")
        return
    was_paused = structured.get("paused")
    state = {}

    def read_word(address):
        error, text, result = client.call("read_memory", {"address": hex(address), "format": "u32", "count": 1})
        expect(not error, short(text))
        return structured_of(result)["values"][0]

    def reads():
        error, text, result = client.call("read_memory", {"address": "0x80000318", "format": "u32", "count": 1})
        expect(not error, short(text))
        size = structured_of(result)["values"][0]
        expect(size in (0x400000, 0x800000), f"osMemSize {size:#x}")
        for address in ("0xA0000318", "0x318"):
            error, text, result = client.call("read_memory", {"address": address, "count": 1})
            expect(not error and structured_of(result)["values"][0] == size, f"{address}: {short(text)}")
        error, text, _ = client.call("read_memory", {"address": "0x80000300", "format": "u8", "count": 32})
        expect(not error and text.count("\n") == 2, short(text))
        error, text, _ = client.call("read_memory", {"address": hex(0x80000000 + size), "count": 1})
        expect(error and "not in RDRAM" in text, f"outside RDRAM: {short(text)}")
        state["mem_size"] = size
        return f"osMemSize {size:#x} through KSEG0, KSEG1 and physical"

    def writes_and_dumps():
        client.call("pause")
        old = read_word(SCRATCH)
        state["scratch"] = old
        error, text, _ = client.call("dump_struct", {"address": "0x80000340", "size": 32, "label": "check-a"})
        expect(not error and "Saved as" in text, short(text))
        error, text, _ = client.call("write_memory", {"address": hex(SCRATCH), "type": "u32", "values": ["0xA5A5A5A5"]})
        expect(not error and f"before: {old:08X}" in text, short(text))
        expect(read_word(SCRATCH) == 0xA5A5A5A5, "the write did not read back")
        error, text, result = client.call("dump_struct", {"address": "0x80000340", "size": 32, "compare_to": "check-a",
                                                          "changed_only": True})
        expect(not error and "1 word(s) changed" in text and "*+018" in text, short(text))
        error, text, _ = client.call("write_memory", {"address": hex(SCRATCH), "type": "u32", "values": [hex(old)]})
        expect(not error and read_word(SCRATCH) == old, "the word was not put back")
        error, text, _ = client.call("write_memory", {"address": hex(SCRATCH), "type": "f32", "floats": [1.5]})
        expect(not error and read_word(SCRATCH) == 0x3FC00000, short(text))
        client.call("write_memory", {"address": hex(SCRATCH), "type": "u32", "values": [hex(old)]})
        expect(read_word(SCRATCH) == old, "the word was not put back")
        return "written, read back, compared and put back while paused"

    def pointer_path():
        error, text, result = client.call("find_pointer_paths", {"address": "0x80000318", "max_depth": 1})
        fixed = structured_of(result).get("fixed", text)
        match = re.search(r"bss ([0-9A-F]{8})-([0-9A-F]{8})", fixed) or re.search(r"([0-9A-F]{8})-([0-9A-F]{8})", fixed)
        expect(match, f"no fixed range: {short(text)}")
        start, end = int(match.group(1), 16), int(match.group(2), 16)
        # a pointer in the fixed data to a heap object
        for address in range(start, min(end, start + 0x10000), 0x800):
            error, text, result = client.call("dump_struct", {"address": hex(address), "size": 2048})
            expect(not error, short(text))
            for word in structured_of(result)["words"]:
                points_to = word.get("points_to", "")
                if word["kind"] == "pointer" and word["word"] < 0xA0000000 and not points_to.startswith(("boot segment", "bss")):
                    location = address + word["offset"]
                    target = word["word"]
                    error, text, result = client.call("find_pointer_paths", {"address": hex(target), "max_depth": 1,
                                                                             "label": "check-paths", "show": 200})
                    expect(not error and f"[{location:08X}]" in text, f"[{location:08X}] not in {short(text)}")
                    error, text, result = client.call("read_memory", {"path": f"[{location:08X}]", "count": 1})
                    expect(not error and f"= {target:08X}" in text, short(text))
                    error, text, _ = client.call("find_pointer_paths", {"check": "check-paths", "address": hex(target)})
                    expect(not error and "lead to" in text and not text.startswith("0 of"), short(text))
                    return f"[{location:08X}] -> {target:08X} found, read and checked; fixed: {short(fixed, 90)}"
        raise AssertionError(f"no pointer to the heap in {start:08X}-{min(end, start + 0x10000):08X}")

    def search():
        size = state["mem_size"]
        error, text, _ = client.call("cheat_search", {"action": "new", "data_type": "u32", "value": hex(size)})
        expect(not error and "candidate" in text, short(text))
        error, text, _ = client.call("cheat_search", {"action": "next", "filter": "previous", "compare": "equal"})
        expect(not error, short(text))
        error, text, result = client.call("cheat_search", {"action": "results", "page_size": 200})
        addresses = [entry["address"] for entry in structured_of(result).get("results", [])]
        expect(not error and 0x80000318 in addresses, short(text))
        return short(text.split("\n")[0], 90)

    def temporary_code_and_watch():
        old = state["scratch"]
        error, text, _ = client.call("set_temporary_code", {"label": "check", "writes": [
            {"address": hex(SCRATCH), "type": "u32", "value": "0x5A5A5A5A"}]})
        expect(not error and "is on" in text, short(text))
        error, text, _ = client.call("list_codes", {"max": 5})
        expect(not error and "GameShark code(s)" in text and "check: " in text, short(text))
        error, text, result = client.call("watch_memory", {"addresses": [hex(SCRATCH)], "frames": 10})
        expect(not error and "constant" in text and "5A5A5A5A" in text, short(text))
        error, text, _ = client.call("set_temporary_code", {"label": "check", "enabled": False})
        expect(not error and "is off" in text, short(text))
        error, text, result = client.call("watch_memory", {"addresses": [hex(SCRATCH)], "frames": 4})
        values = structured_of(result)["addresses"][0]["values"]
        expect(not error and values[-1] == old, f"not put back: {short(text)}")
        return "held at every VI, then put back"

    def experiment():
        old = state["scratch"]
        error, text, result = client.call("test_memory_write", {
            "writes": [{"address": hex(SCRATCH), "type": "u32", "value": "0x11111111"}], "reference": "agent-check",
            "settle_frames": 2, "measure_frames": 10, "max_width": 160}, timeout=300)
        expect(not error and "Baseline (no write)" in text and re.search(r"With the writes: \d+ frames", text),
               short(text, 400))
        expect("HUNG" not in text, short(text, 400))
        for index, block in enumerate(b for b in result.get("content", []) if b.get("type") == "image"):
            if out_dir:
                os.makedirs(out_dir, exist_ok=True)
                with open(os.path.join(out_dir, f"test_memory_write-{index}.png"), "wb") as file:
                    file.write(base64.b64decode(block["data"]))
        expect(read_word(SCRATCH) == old, "the reference did not put the word back")
        return short(text.split("\n")[2], 120)

    def restore():
        error, text, _ = client.call("resume" if not was_paused else "pause")
        expect(not error, short(text))
        return "left " + ("paused" if was_paused else "running")

    for name, function in (("read_memory", reads),
                           ("write_memory, dump_struct compare", writes_and_dumps),
                           ("find_pointer_paths, path read, check", pointer_path),
                           ("cheat_search", search),
                           ("set_temporary_code, watch_memory, list_codes", temporary_code_and_watch),
                           ("test_memory_write", experiment),
                           ("restore the pause state", restore)):
        checks.run(name, function)


def debug_checks(client, checks):
    error, text, result = client.call("get_status")
    structured = structured_of(result)
    if not structured.get("running"):
        print("SKIP debugger checks: no game is running")
        return
    was_paused = structured.get("paused")
    game_cpu = structured.get("cpu_emulator")
    state = {}

    def call(tool, arguments=None, timeout=120):
        error, text, result = client.call(tool, arguments, timeout=timeout)
        expect(not error, f"{tool}: {short(text, 300)}")
        return text, structured_of(result)

    def cpu():
        return call("get_status")[1].get("cpu_emulator")

    def profile():
        call("resume")
        text, result = call("profile_functions", {"vis": 30, "top": 20}, timeout=180)
        functions = result.get("functions", [])
        expect(functions, short(text))
        good = [f for f in functions if f.get("returns", 0) >= 1 and f.get("instructions", 0) >= 8]
        expect(good, "no function with a return and 8 instructions or more")
        state["target"] = good[0]["target"]
        expect(cpu() == game_cpu, "the CPU emulator did not go back after the profile")
        return f"{len(functions)} functions; target {state['target']} ({good[0]['calls'] / result['vis']:.1f} calls per VI)"

    def disassemble():
        text, result = call("disassemble", {"address": state["target"], "whole_function": True})
        expect(result.get("complete") and result.get("returns", 0) >= 1, short(text))
        state["words"] = re.findall(r"^\s*(?:=>|\*)?\s*[0-9A-F]{8}: ([0-9A-F]{8})", text, re.M)[:2]
        expect(len(state["words"]) == 2, short(text))
        return short(text.split("\n")[0], 120)

    def trace():
        text, result = call("trace_function", {"address": state["target"], "vis": 20}, timeout=180)
        expect(result.get("calls", 0) > 0 and result.get("returns", 0) > 0, short(text))
        return f"{result['calls']} calls, {result['returns']} returns"

    def breakpoint_stop():
        target = state["target"].upper().zfill(8)
        text, result = call("set_breakpoint", {"address": state["target"]})
        state["bp"] = result["ids"][0]
        expect(cpu() == 0, "breakpoints need the pure interpreter")
        text, result = call("continue", {"timeout_ms": 5000})
        expect(result.get("stopped") and result.get("pc") == target and result.get("breakpoint") == state["bp"],
               f"{result} {short(text)}")
        vis = call("get_status")[1]["vis"]
        time.sleep(0.5)
        expect(call("get_status")[1]["vis"] == vis, "the game ran on while stopped")
        text, _ = call("get_registers", {"fpu": True})
        expect("exact" in text, short(text))
        text, result = call("step_instruction", {"count": 3})
        expect("Stepped 3" in text, short(text))
        text, _ = call("get_callstack")
        expect("#1 ra" in text, short(text))
        error, text, _ = client.call("save_state", {"label": "agent-check-never"})
        expect(error and "stopped by the debugger" in text, f"save_state at a stop: {short(text)}")
        text, result = call("continue", {"timeout_ms": 5000})
        expect(result.get("stopped") and result.get("breakpoint") == state["bp"], short(text))
        return f"stopped at {target}, registers, 3 steps, call stack, savestate refused, stopped again"

    def return_stop():
        call("set_breakpoint", {"address": state["target"], "on_return": True})
        call("remove_breakpoint", {"id": state["bp"]})
        text, result = call("continue", {"timeout_ms": 5000})
        expect(result.get("stopped") and result.get("kind") == "return", f"{result} {short(text)}")
        call("remove_breakpoint", {"all": True})
        time.sleep(0.5)
        expect(cpu() == game_cpu, "the CPU emulator did not go back after remove_breakpoint all")
        return f"stopped at {result['pc']} in the caller"

    def counter():
        call("pause")
        call("cheat_search", {"action": "new", "data_type": "u32"})
        for frames in (1, 1, 2):
            call("advance_frames", {"frames": frames})
            text, result = call("cheat_search", {"action": "next", "filter": "previous", "compare": "greater"})
        text, result = call("cheat_search", {"action": "results", "page_size": 200})
        candidates = [(r["address"], r["value"]) for r in result.get("results", []) if r["value"] < 0x10000000]
        expect(candidates, short(text))
        call("advance_frames", {"frames": 1})
        for address, value in candidates:
            now = call("read_memory", {"address": hex(address), "count": 1})[1]["values"][0]
            if 1 <= now - value <= 2:
                state["counter"] = address
                break
        expect("counter" in state, f"no counter rising by 1 or 2 per frame among {len(candidates)}")
        call("resume")
        text, result = call("trace_memory", {"address": hex(state["counter"]), "vis": 20}, timeout=180)
        expect(result.get("accesses", 0) > 0, short(text))
        return f"{state['counter']:08X}: {result['accesses']} write(s) in 20 VIs"

    def watchpoint():
        text, result = call("set_watchpoint", {"address": hex(state["counter"])})
        text, result = call("continue", {"timeout_ms": 5000})
        expect(result.get("stopped") and result.get("kind") == "write", f"{result} {short(text)}")
        call("remove_breakpoint", {"all": True})
        return f"stopped at {result['pc']} writing {result.get('value')} to {result.get('address')}"

    def break_now():
        text, result = call("break_now")
        expect(result.get("stopped"), short(text))
        text, result = call("continue", {"timeout_ms": 300})
        expect(result.get("stopped") is False, short(text))
        call("remove_breakpoint", {"all": True})
        time.sleep(0.5)
        expect(cpu() == game_cpu, "the CPU emulator did not go back")
        return "stopped, then ran on"

    def patches():
        target = state["target"]
        error, text, result = client.call("test_patches", {
            "reference": "agent-check", "measure_frames": 15, "hang_ms": 2000, "screenshots": 0,
            "candidates": [{"address": target, "template": "words", "words": state["words"], "label": "unchanged"},
                           {"address": target, "template": "words", "words": ["1000FFFF", "00000000"],
                            "label": "loop"}]}, timeout=300)
        if error and "cartridge" in text:
            return "refused: the recompiler runs that code from the cartridge (GoldenEye)"
        expect(not error, short(text, 400))
        candidates = structured_of(result).get("candidates", [])
        expect(len(candidates) == 2, short(text, 400))
        unchanged, loop = candidates
        expect(unchanged.get("skipped") or not unchanged["hung"], f"unchanged hung: {short(text, 400)}")
        if loop.get("held", True) and not loop.get("skipped"):
            expect(loop["hung"], f"the infinite loop did not hang: {short(text, 400)}")
        text, _ = call("disassemble", {"address": target, "count": 2})
        words = re.findall(r"^\s*(?:=>|\*)?\s*[0-9A-F]{8}: ([0-9A-F]{8})", text, re.M)[:2]
        expect(words == state["words"], f"a patch stayed: {words}")
        return short(text.split("\n")[0], 60) + "; the loop hung, nothing stayed"

    def frame_rate():
        text, result = call("measure_frame_rate", {"vis": 60}, timeout=60)
        expect(result.get("frames_per_vi", 0) > 0, short(text))
        return short(text, 90)

    def restore():
        text, result = call("list_breakpoints")
        expect("debugger is off" in text.lower(), short(text))
        expect(cpu() == game_cpu, "the CPU emulator is not the game's")
        call("resume" if not was_paused else "pause")
        return "no breakpoint left, the game's CPU emulator, left " + ("paused" if was_paused else "running")

    for name, function in (("profile_functions", profile),
                           ("disassemble whole_function", disassemble),
                           ("trace_function", trace),
                           ("set_breakpoint, continue, registers, steps", breakpoint_stop),
                           ("set_breakpoint on_return", return_stop),
                           ("cheat_search for a counter, trace_memory", counter),
                           ("set_watchpoint", watchpoint),
                           ("break_now", break_now),
                           ("test_patches", patches),
                           ("measure_frame_rate", frame_rate),
                           ("restore", restore)):
        checks.run(name, function)
    # whatever failed above: no breakpoint left behind
    client.call("remove_breakpoint", {"all": True})


def decode_png(data):
    """(width, height, channels, rows) of an 8-bit RGB or RGBA PNG without interlacing."""
    expect(data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG")
    position, idat, width, height, channels = 8, bytearray(), 0, 0, 3
    while position + 8 <= len(data):
        length = int.from_bytes(data[position:position + 4], "big")
        kind = data[position + 4:position + 8]
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height = int.from_bytes(body[0:4], "big"), int.from_bytes(body[4:8], "big")
            expect(body[8] == 8 and body[9] in (2, 6) and body[12] == 0, f"PNG type {body[8]}/{body[9]}/{body[12]}")
            channels = 3 if body[9] == 2 else 4
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    rows, previous, at = [], bytearray(stride), 0
    for _ in range(height):
        kind, line = raw[at], bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        for x in range(stride):
            left = line[x - channels] if x >= channels else 0
            if kind == 1:
                line[x] = (line[x] + left) & 255
            elif kind == 2:
                line[x] = (line[x] + previous[x]) & 255
            elif kind == 3:
                line[x] = (line[x] + ((left + previous[x]) >> 1)) & 255
            elif kind == 4:
                up, corner = previous[x], previous[x - channels] if x >= channels else 0
                p = left + up - corner
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - corner)
                line[x] = (line[x] + (left if pa <= pb and pa <= pc else up if pb <= pc else corner)) & 255
        rows.append(line)
        previous = line
    return width, height, channels, rows


def png_images(result):
    return [base64.b64decode(block["data"]) for block in result.get("content", []) if block.get("type") == "image"]


def picture_difference(a, b, a_x=0):
    """The largest channel difference between picture b and the part of picture a that starts at column a_x."""
    aw, ah, ac, arows = a
    bw, bh, bc, brows = b
    expect(ah == bh and a_x + bw <= aw, f"sizes {aw}x{ah} and {bw}x{bh}")
    largest = 0
    for y in range(bh):
        ra, rb = arows[y], brows[y]
        for x in range(bw):
            for c in range(3):
                largest = max(largest, abs(ra[(a_x + x) * ac + c] - rb[x * bc + c]))
    return largest


def report_checks(client, checks, out_dir):
    error, text, result = client.call("get_status")
    structured = structured_of(result)
    if not structured.get("running"):
        print("SKIP report checks: no game is running")
        return
    was_paused = structured.get("paused")
    title = "agent_check report"
    state = {}

    def call(tool, arguments=None, timeout=120):
        error, text, result = client.call(tool, arguments, timeout=timeout)
        expect(not error, f"{tool}: {short(text, 300)}")
        return text, result

    def read_json():
        with open(os.path.join(state["folder"], "report.json"), encoding="utf-8") as file:
            return json.load(file)

    def create():
        pins = [{"u": 0.5, "v": 0.55, "note": "the centre"},
                {"u": 0.3, "v": 0.3, "u2": 0.45, "v2": 0.4, "note": "a box"}]
        started = time.time()
        text, result = call("create_report", {"title": title, "where": "agent_check", "what_wrong": "A check",
                                              "pins": pins, "max_width": 320}, timeout=180)
        seconds = time.time() - started
        match = re.search(r"^Saved (.+?)\. Emulation", text, re.M)
        expect(match, short(text))
        state["folder"] = match.group(1)
        for name in ("report.json", "report.md", "state.sav", "pins/1.txt", "pins/2.txt", "config/settings.txt"):
            expect(os.path.isfile(os.path.join(state["folder"], name)), f"no {name}")
        state["vr"] = "the headset's eyes" in text
        drawmap = re.search(r"^- Draw map: (.+)$", text, re.M)
        if drawmap and "cells" in drawmap.group(1):
            for name in ("capture/drawmap-left.png", "capture/drawmap-right.png", "capture/draws.bin",
                         "screenshot-marked-left.png"):
                expect(os.path.isfile(os.path.join(state["folder"], name)), f"no {name}")
            expect("Draw #" in text, "no pin found a draw")
        return f"{seconds:.1f} s; draw map: {drawmap.group(1) if drawmap else 'none'}"

    def report_json():
        report = read_json()
        expect(report.get("schema") == 1 and report.get("title") == title, short(json.dumps(report)))
        expect(len(report.get("pins", [])) == 2 and report["pins"][1].get("box"), "pins")
        # in VR the picture is shown frames after the savestate; outside VR it is the savestate's own
        expect(report.get("frames_to_picture", -1) >= (1 if state["vr"] else 0),
               f"frames_to_picture {report.get('frames_to_picture')}")
        return f"frames_to_picture {report['frames_to_picture']}, pin 1 draw {report['pins'][0].get('draw')}"

    def listed():
        text, _ = call("list_reports")
        for line in text.splitlines():
            if line.rstrip().endswith(state["folder"]):
                state["number"] = line.split(".")[0]
        expect("number" in state, "not listed")
        reports = os.path.dirname(os.path.dirname(state["folder"]))
        with open(os.path.join(reports, "index.md"), encoding="utf-8") as file:
            expect(os.path.basename(state["folder"]) in file.read(), "not in index.md")
        return f"number {state['number']}"

    def get():
        text, result = call("get_report", {"report": state["number"], "max_width": 320})
        expect(f"# {title}" in text, short(text))
        images = png_images(result)
        expect(len(images) == (2 if state["vr"] else 1), f"{len(images)} picture(s)")
        if out_dir:
            os.makedirs(out_dir, exist_ok=True)
            with open(os.path.join(out_dir, "report.png"), "wb") as file:
                file.write(images[0])
        return f"{len(images)} picture(s)"

    def status():
        call("set_report_status", {"report": state["number"], "status": "fix ready", "note": "agent_check"})
        call("set_report_status", {"report": state["number"], "status": "still there", "note": "agent_check"})
        report = read_json()
        history = report.get("history", [])
        expect(report.get("status") == "still there" and len(history) == 2, short(json.dumps(history)))
        return "fix ready, then still there"

    def load():
        text, result = call("load_report", {"report": state["number"], "max_width": 320}, timeout=120)
        expect("Loaded the savestate" in text, short(text))
        shot = decode_png(png_images(result)[0])
        _, result = call("get_report", {"report": state["number"], "max_width": 320, "pins": False})
        pictures = [decode_png(data) for data in png_images(result)]
        largest = [picture_difference(shot, picture, 0 if i == 0 else shot[0] - picture[0])
                   for i, picture in enumerate(pictures)]
        expect(max(largest) <= 2, f"the picture differs from the report's (largest difference {largest})")
        return f"same picture (largest difference {max(largest)})"

    def delete():
        folder = state["folder"]
        shutil.rmtree(folder)
        game = os.path.dirname(folder)
        if not os.listdir(game):
            os.rmdir(game)
        call("list_reports")
        with open(os.path.join(os.path.dirname(game), "index.md"), encoding="utf-8") as file:
            expect(os.path.basename(folder) not in file.read(), "still in index.md")
        return "the folder and its index line are gone"

    checks.run("create_report", create)
    if "folder" not in state:
        return
    checks.run("report.json", report_json)
    checks.run("list_reports and index.md", listed)
    if "number" in state:
        checks.run("get_report", get)
        checks.run("set_report_status", status)
        checks.run("load_report gives the report's picture", load)
    checks.run("delete the check's report", delete)
    recording_checks(client, checks)
    if not was_paused:
        client.call("resume")


def recording_checks(client, checks):
    """R2: record_report, press_input, create_report recording=true (its frames drawn, a pin on a frame),
    play_report to the end (every command at its VI) and to a frame; the report is deleted at the end."""
    title = "agent_check recording"
    state = {}

    def call(tool, arguments=None, timeout=120):
        error, text, result = client.call(tool, arguments, timeout=timeout)
        expect(not error, f"{tool}: {short(text, 300)}")
        return text, result

    def read_json(name):
        with open(os.path.join(state["folder"], name), encoding="utf-8") as file:
            return json.load(file)

    def record():
        call("record_report", {"action": "cancel"})
        text, _ = call("record_report", {"action": "start"}, timeout=60)
        expect("Recording from a new savestate" in text, short(text))
        steps = [{"stick": {"x": 0, "y": 1}, "frames": 40}, {"press": ["A"], "frames": 6}, {"frames": 20},
                 {"stick": {"x": 1, "y": 0}, "frames": 30}]
        call("press_input", {"steps": steps, "screenshot": False}, timeout=60)
        text, _ = call("record_report")
        expect("Recording:" in text, short(text))
        return text.splitlines()[0]

    def create():
        pins = [{"u": 0.5, "v": 0.5, "frame": 5, "note": "a recording frame"}]
        text, _ = call("create_report", {"title": title, "recording": True, "pins": pins, "max_width": 320},
                       timeout=300)
        match = re.search(r"^Saved (.+?)\. Emulation", text, re.M)
        expect(match, short(text))
        state["folder"] = match.group(1)
        for name in ("recording/start.sav", "recording/inputs.jsonl", "recording/info.json",
                     "recording/frames/frames.jsonl", "recording/frames/info.json", "recording/frames/000005.jpg",
                     "pins/frame-000005.png", "state.sav"):
            expect(os.path.isfile(os.path.join(state["folder"], name)), f"no {name}")
        report = read_json("report.json")
        expect(report.get("has_recording") and report["pins"][0].get("frame") == 5, short(json.dumps(report)))
        frames = read_json("recording/frames/info.json")
        expect(frames.get("complete") and frames.get("frames", 0) >= 6 and frames.get("max_drift_vis") == 0,
               short(json.dumps(frames)))
        return f"{frames['frames']} frames"

    def listed():
        text, _ = call("list_reports")
        for line in text.splitlines():
            if line.rstrip().endswith(state["folder"]):
                state["number"] = line.split(".")[0]
                expect("recording" in line, line)
        expect("number" in state, "not listed")
        return f"number {state['number']}"

    def play():
        text, _ = call("play_report", {"report": state["number"]}, timeout=180)
        expect("to its end" in text and "exactly as recorded" in text, short(text))
        return short(text.splitlines()[0], 100)

    def play_to_frame():
        text, _ = call("play_report", {"report": state["number"], "frame": 5}, timeout=120)
        expect("to its frame 5 and paused" in text, short(text))
        return "paused on frame 5"

    def delete():
        folder = state["folder"]
        shutil.rmtree(folder)
        game = os.path.dirname(folder)
        if not os.listdir(game):
            os.rmdir(game)
        call("list_reports")
        return "deleted"

    checks.run("record_report and press_input", record)
    checks.run("create_report recording=true", create)
    if "folder" not in state:
        call("record_report", {"action": "cancel"})
        return
    checks.run("list_reports shows the recording", listed)
    if "number" in state:
        checks.run("play_report to the end", play)
        checks.run("play_report frame=5", play_to_frame)
    checks.run("delete the recording's report", delete)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=7364)
    parser.add_argument("--token", default="")
    parser.add_argument("--game", action="store_true", help="also run the checks that need a running game")
    parser.add_argument("--vr", action="store_true", help="also run the checks that need a VR session (implies --game)")
    parser.add_argument("--memory", action="store_true", help="also run the memory and code checks (implies --game)")
    parser.add_argument("--debug", action="store_true", help="also run the debugger checks (implies --game)")
    parser.add_argument("--reports", action="store_true", help="also run the issue report checks (implies --game)")
    parser.add_argument("--menu", action="store_true", help="also run the VR menu checks (implies --game)")
    parser.add_argument("--out", default="", help="directory for the screenshots")
    args = parser.parse_args()

    client = Client(args.port, args.token)
    checks = Checks()
    try:
        status, _ = client.legacy("ping", timeout=5)
    except OSError as error:
        print(f"No server on 127.0.0.1:{args.port} ({error}). Turn it on in RMG: Settings > VR > Agent Server.")
        return 2
    if status == 401:
        print("The server wants a token (Settings > VR > Agent Server > Token): pass it with --token.")
        return 2
    protocol_checks(client, checks)
    if args.game or args.vr or args.memory or args.debug or args.reports or args.menu:
        game_checks(client, checks, args.out)
    if args.vr:
        vr_checks(client, checks, args.out)
    if args.memory:
        memory_checks(client, checks, args.out)
    if args.debug:
        debug_checks(client, checks)
    if args.reports:
        report_checks(client, checks, args.out)
    if args.menu:
        menu_checks(client, checks, args.out)
    print(f"{checks.passed} passed, {checks.failed} failed")
    return 1 if checks.failed else 0


if __name__ == "__main__":
    sys.exit(main())
