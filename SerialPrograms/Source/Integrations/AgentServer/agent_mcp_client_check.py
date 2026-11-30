"""Check the Agent API with the official MCP Python SDK.

Starts SerialPrograms' agent test server (fake backend, no GUI, no devices),
connects to it with the `mcp` package's Streamable HTTP client, and checks:
  - initialize, tools/list and list_programs,
  - open_program and program_status, and their tool errors,
  - start_program, stop_program and wait_for_program: a timeout, a wait
    that a stop from a second call ends, an over-cap timeout, and starting
    a running program or stopping a stopped one,
  - get_options and set_options: round trip, a partial update, and rejected
    updates (invalid value, unknown name) that change nothing,
  - list_locations: its exact shape, the same slugs in the same order as the
    research bridge's test fixture, and (if the bridge's own Python package
    can be imported) that the bridge accepts it; then the Fast Travel To
    program's destination takes a listed slug and rejects an unknown one,
  - screenshot (a PNG image block) and a short press_buttons, and that
    press_buttons is refused while the program runs,
  - two tool calls at once,
  - a notification and a ping while a tool call is running,
  - a fresh session after the first one ends.
The fake list_programs takes 300 ms, so the concurrent calls really overlap.

Usage (needs `pip install mcp`; nothing else):
    python agent_mcp_client_check.py --exe <build>/SerialPrograms.exe
or, against a test server that is already running:
    python agent_mcp_client_check.py --url http://127.0.0.1:<port>/mcp --token <token>

Exits 0 if every check passes, 1 otherwise.
"""

import argparse
import asyncio
import base64
import json
import os
import queue
import subprocess
import sys
import threading
import time

from mcp import ClientSession
from mcp.client.streamable_http import create_mcp_http_client, streamable_http_client
import mcp.types as types


READY_PREFIX = "AGENT_TEST_SERVER_READY"
READY_TIMEOUT_S = 120

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))
RESEARCH_BRIDGE_DIR = os.path.join(REPO_ROOT, "AgentIntegrations", "ResearchBridge")
RESEARCH_BRIDGE_LOCATIONS = os.path.join(RESEARCH_BRIDGE_DIR, "tests", "fixtures", "locations.json")
FAST_TRAVEL_TO = "PokemonLZA:FastTravelTo"


class CheckFailed(Exception):
    pass


def check(condition, message):
    if not condition:
        raise CheckFailed(message)


def start_test_server(exe):
    """Start `exe --agent-api-test-server`; return (process, url, token, output lines)."""
    process = subprocess.Popen(
        [exe, "--agent-api-test-server"],
        cwd=os.path.dirname(os.path.abspath(exe)),
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    lines = queue.Queue()

    def pump():
        for line in process.stdout:
            lines.put(line.rstrip("\n"))
        lines.put(None)

    threading.Thread(target=pump, daemon=True).start()

    output = []
    deadline = time.monotonic() + READY_TIMEOUT_S
    while time.monotonic() < deadline:
        try:
            line = lines.get(timeout=1)
        except queue.Empty:
            continue
        if line is None:
            raise CheckFailed("The test server exited before it was ready:\n" + "\n".join(output))
        output.append(line)
        if line.startswith(READY_PREFIX):
            fields = dict(item.split("=", 1) for item in line.split()[1:])
            url = "http://127.0.0.1:" + fields["port"] + "/mcp"
            return process, url, fields["token"], output, lines
    process.kill()
    raise CheckFailed("The test server did not become ready:\n" + "\n".join(output))


def stop_test_server(process):
    try:
        process.stdin.write("quit\n")
        process.stdin.flush()
        process.stdin.close()
    except OSError:
        pass
    try:
        process.wait(timeout=30)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


async def check_list_programs(session, label):
    result = await session.call_tool("list_programs", {})
    check(isinstance(result, types.CallToolResult), label + ": not a tool result: " + repr(result))
    check(not result.is_error, label + ": list_programs failed: " + repr(result.content))
    structured = result.structured_content
    check(structured is not None, label + ": no structuredContent")
    programs = structured["programs"]
    check(structured["count"] == len(programs) and len(programs) > 0, label + ": bad program list: " + repr(structured))
    for program in programs:
        for key in ("identifier", "display_name", "category", "section"):
            check(key in program, label + ": a program has no " + key + ": " + repr(program))
    return programs


def text_of(result):
    return " ".join(item.text for item in result.content if isinstance(item, types.TextContent))


async def check_status_tool(session, tool, arguments, identifier):
    result = await session.call_tool(tool, arguments)
    check(not result.is_error, tool + " failed: " + text_of(result))
    status = result.structured_content
    check(status is not None and status["identifier"] == identifier, tool + ": wrong program: " + repr(status))
    check(status["state"] == "stopped", tool + ": wrong state: " + repr(status))
    for key in ("stats", "last_state_change"):
        check(key in status, tool + ": no " + key + ": " + repr(status))


async def check_tool_error(session, tool, arguments, expected):
    result = await session.call_tool(tool, arguments)
    check(result.is_error, tool + " should have failed: " + repr(result))
    check(expected in text_of(result), tool + ": expected an error with " + repr(expected) + ", got: " + text_of(result))


async def check_open_program(session, programs):
    await check_tool_error(session, "program_status", {}, "no program is open")
    identifier = programs[0]["identifier"]
    await check_status_tool(session, "open_program", {"identifier": identifier}, identifier)
    await check_status_tool(session, "program_status", {}, identifier)
    await check_tool_error(session, "open_program", {"identifier": "NoSuchGame:NoSuchProgram"}, "unknown program identifier")
    await check_status_tool(session, "program_status", {}, identifier)


async def call_ok(session, tool, arguments):
    result = await session.call_tool(tool, arguments)
    check(not result.is_error, tool + " failed: " + text_of(result))
    check(result.structured_content is not None, tool + ": no structuredContent")
    return result.structured_content


async def check_start_stop_wait(session, identifier):
    started = await call_ok(session, "start_program", {})
    check(started["identifier"] == identifier, "start_program: wrong program: " + repr(started))
    check(started["state"] == "running" and started["changed"] is True, "start_program: " + repr(started))
    check(started["last_stop"] is None, "start_program: last_stop isn't null: " + repr(started))
    again = await call_ok(session, "start_program", {})
    check(again["changed"] is False and "nothing changed" in again["note"], "start_program while running: " + repr(again))

    waited = await call_ok(session, "wait_for_program", {"timeout_s": 0.3})
    check(waited["changed"] is False and waited["state"] == "running", "wait_for_program timeout: " + repr(waited))

    #  A long wait (above the cap) ends when a second call stops the program.
    async def stop_later():
        await asyncio.sleep(0.3)
        return await call_ok(session, "stop_program", {})

    started_at = time.monotonic()
    waited, stopped = await asyncio.gather(
        call_ok(session, "wait_for_program", {"timeout_s": 100000}),
        stop_later(),
    )
    elapsed = time.monotonic() - started_at
    check(elapsed < 10, "wait_for_program didn't return on the stop: %.1f s" % elapsed)
    check(waited["changed"] is True and waited["clamped_from"] == 100000, "wait_for_program over the cap: " + repr(waited))
    check(waited["timeout_s"] < 100000, "wait_for_program wasn't clamped: " + repr(waited))
    check(stopped["state"] == "stopped" and stopped["changed"] is True, "stop_program: " + repr(stopped))
    check(stopped["last_stop"]["reason"] == "stopped", "stop_program: wrong last_stop: " + repr(stopped))

    again = await call_ok(session, "stop_program", {})
    check(again["changed"] is False and "nothing changed" in again["note"], "stop_program while stopped: " + repr(again))
    await check_tool_error(session, "wait_for_program", {"timeout_s": -1}, "must be >= 0")


async def get_options(session):
    result = await session.call_tool("get_options", {})
    check(not result.is_error, "get_options failed: " + text_of(result))
    options = result.structured_content["options"]
    check(isinstance(options, dict) and len(options) > 0, "get_options: no options: " + repr(result.structured_content))
    return options


async def check_options(session):
    before = await get_options(session)
    result = await session.call_tool("set_options", {"options": before})
    check(not result.is_error, "set_options round trip failed: " + text_of(result))
    check(await get_options(session) == before, "the set_options round trip changed the options")

    result = await session.call_tool("set_options", {"options": {"PERIODIC_SAVE": 50}})
    check(not result.is_error, "set_options failed: " + text_of(result))
    check(result.structured_content["options"] == {"PERIODIC_SAVE": 50}, "set_options: wrong result: " + repr(result.structured_content))
    expected = dict(before, PERIODIC_SAVE=50)
    check(await get_options(session) == expected, "set_options changed more than PERIODIC_SAVE")

    await check_tool_error(session, "set_options", {"options": {"PERIODIC_SAVE": 5000, "NO_SUCH_OPTION": 1}}, "(2 problems)")
    await check_tool_error(session, "set_options", {"options": {"WALK_DIRECTION": "backward"}}, "option 'WALK_DIRECTION'")
    check(await get_options(session) == expected, "a rejected set_options changed the options")


async def check_locations(session):
    """Returns a note on whether the research bridge's parser was run."""
    result = await session.call_tool("list_locations", {})
    check(not result.is_error, "list_locations failed: " + text_of(result))
    structured = result.structured_content
    check(json.loads(text_of(result)) == structured, "list_locations: the text isn't the structured content")
    check(isinstance(structured, dict) and set(structured) == {"locations"}, "list_locations: wrong shape: " + repr(structured))
    locations = structured["locations"]
    for location in locations:
        check(isinstance(location, dict) and set(location) == {"slug", "display_name"}, "list_locations: wrong entry: " + repr(location))

    with open(RESEARCH_BRIDGE_LOCATIONS, encoding="utf-8") as file:
        fixture = json.load(file)
    expected = [location["slug"] for location in fixture["locations"]]
    slugs = [location["slug"] for location in locations]
    check(slugs == expected, "list_locations: the slugs differ from the research bridge's fixture:\n  got      " + repr(slugs) + "\n  expected " + repr(expected))

    try:
        sys.path.insert(0, RESEARCH_BRIDGE_DIR)
        from research_bridge.locations import parse_location_list
    except ImportError as e:
        bridge_note = "research bridge parser not run (" + str(e) + ")"
    else:
        try:
            parsed = parse_location_list(structured)
        except Exception as e:
            raise CheckFailed("the research bridge rejects list_locations: " + str(e))
        check(list(parsed) == slugs, "the research bridge read the list differently: " + repr(parsed))
        bridge_note = "the research bridge accepts it"

    await call_ok(session, "open_program", {"identifier": FAST_TRAVEL_TO})
    changed = await call_ok(session, "set_options", {"options": {"DESTINATION": slugs[1]}})
    check(changed["options"] == {"DESTINATION": slugs[1]}, "set_options DESTINATION: " + repr(changed))
    await check_tool_error(session, "set_options", {"options": {"DESTINATION": "no-such-spot"}}, "option 'DESTINATION'")
    options = await get_options(session)
    check(options["DESTINATION"] == slugs[1], "a rejected destination changed the options: " + repr(options))
    return str(len(locations)) + " travel spots, " + bridge_note


async def check_screenshot_and_inputs(session):
    result = await session.call_tool("screenshot", {"box": [0, 0, 0.5, 0.5]})
    check(not result.is_error, "screenshot failed: " + text_of(result))
    images = [item for item in result.content if isinstance(item, types.ImageContent)]
    check(len(images) == 1 and images[0].mime_type == "image/png", "screenshot: no PNG image block: " + repr(result.content)[:300])
    check(base64.b64decode(images[0].data).startswith(b"\x89PNG\r\n\x1a\n"), "screenshot: the image isn't a PNG")
    size = result.structured_content["screenshot"]
    check(size["width"] * 2 == size["frame_width"], "screenshot: the box wasn't applied: " + repr(size))

    pressed = await call_ok(session, "press_buttons", {"buttons": "A", "hold_ms": 50, "release_ms": 50, "observe": False})
    check(pressed["presses"] == 1 and pressed["done"] == "press A", "press_buttons: " + repr(pressed))

    await call_ok(session, "start_program", {})
    await check_tool_error(session, "press_buttons", {"buttons": "A"}, "direct inputs are refused")
    await call_ok(session, "stop_program", {})


async def run_checks(url, token):
    http_client = create_mcp_http_client(headers={"Authorization": "Bearer " + token})
    async with http_client:
        async with streamable_http_client(url, http_client=http_client) as (read_stream, write_stream):
            async with ClientSession(read_stream, write_stream) as session:
                init = await session.initialize()
                check(init.server_info.name == "pokemon-automation", "wrong server name: " + repr(init.server_info))
                print("ok   initialize: protocol " + str(init.protocol_version))

                tools = await session.list_tools()
                names = [tool.name for tool in tools.tools]
                for name in ("list_programs", "open_program", "program_status", "start_program", "stop_program", "wait_for_program", "get_options", "set_options", "list_locations", "screenshot", "press_buttons"):
                    check(name in names, "tools/list has no " + name + ": " + repr(names))
                print("ok   tools/list: " + ", ".join(names))

                programs = await check_list_programs(session, "list_programs")
                print("ok   list_programs: " + str(len(programs)) + " programs")

                await check_open_program(session, programs)
                print("ok   open_program and program_status: " + programs[0]["identifier"])

                await check_start_stop_wait(session, programs[0]["identifier"])
                print("ok   start_program, stop_program and wait_for_program")

                await check_options(session)
                print("ok   get_options and set_options")

                note = await check_locations(session)
                print("ok   list_locations and the Fast Travel To destination: " + note)

                await check_screenshot_and_inputs(session)
                print("ok   screenshot, press_buttons, and press_buttons refused while running")

                started = time.monotonic()
                first, second = await asyncio.gather(
                    check_list_programs(session, "concurrent call 1"),
                    check_list_programs(session, "concurrent call 2"),
                )
                check(first == second, "the two concurrent calls disagree")
                print("ok   two concurrent tool calls (%.2f s)" % (time.monotonic() - started))

                async def notify_during_call():
                    await asyncio.sleep(0.1)
                    #  Cancelling an unknown request is allowed and ignored.
                    await session.send_notification(types.CancelledNotification(
                        params=types.CancelledNotificationParams(request_id=987654, reason="agent check"),
                    ))
                    await session.send_ping()

                await asyncio.gather(
                    check_list_programs(session, "call with a notification"),
                    notify_during_call(),
                )
                print("ok   notification and ping during a tool call")

        #  A second session on the same HTTP client, after the first ended.
        async with streamable_http_client(url, http_client=http_client) as (read_stream, write_stream):
            async with ClientSession(read_stream, write_stream) as session:
                await session.initialize()
                await check_list_programs(session, "second session")
                print("ok   second session")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--exe", help="SerialPrograms executable to start with --agent-api-test-server")
    parser.add_argument("--url", help="URL of a test server that is already running")
    parser.add_argument("--token", help="access token of that test server")
    args = parser.parse_args()
    if bool(args.exe) == bool(args.url) or (args.url and not args.token):
        parser.error("give either --exe, or --url and --token")

    process = None
    output = []
    lines = None
    try:
        if args.exe:
            process, url, token, output, lines = start_test_server(args.exe)
        else:
            url, token = args.url, args.token
        print("Testing " + url)
        asyncio.run(run_checks(url, token))
        print("PASSED: all checks")
        return 0
    except Exception as e:
        #  The SDK reports transport failures as exception groups.
        print("FAILED: " + type(e).__name__ + ": " + str(e))
        for inner in getattr(e, "exceptions", []):
            print("    " + type(inner).__name__ + ": " + str(inner))
        return 1
    finally:
        if process is not None:
            stop_test_server(process)
            while lines is not None:
                try:
                    line = lines.get_nowait()
                except queue.Empty:
                    break
                if line is None:
                    break
                output.append(line)
            server_lines = [line for line in output if "[AgentServer]" in line]
            print("--- test server log (" + str(len(server_lines)) + " agent lines) ---")
            for line in server_lines:
                print(line)


if __name__ == "__main__":
    sys.exit(main())
