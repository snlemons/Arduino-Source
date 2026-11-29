# Agent API (MCP)

Lets AI agents (Claude Code, Codex, Hermes and other
[MCP](https://modelcontextprotocol.io) clients) drive SerialPrograms' programs,
while you watch in the app. It runs as a service inside the app, not as a program
panel, so it can work with any program.

## Using it

1. Open **Settings** (Global Settings) and find **Agent API (MCP)**.
2. Press **Generate Token** (or enter your own long random string), then tick the
   group's checkbox to turn the service on. It is off by default.
3. Connect the agent to `http://127.0.0.1:8765/mcp` (transport "Streamable HTTP")
   with the header `Authorization: Bearer <token>`. For example, for Claude Code:

   ```bash
   claude mcp add --transport http pokemon-automation http://127.0.0.1:8765/mcp --header "Authorization: Bearer <token>"
   ```

The **Status** line in the group shows where the service listens, whether an agent
is connected and when it was last seen, and the agent's last action. An agent that
sends nothing for 10 minutes is no longer shown as connected (its MCP session ends;
the client starts a new one on its next request). Every tool call is also written
to the log with its arguments (never the token).

### Reaching it from a container or another computer

By default only this computer can connect. For an agent in a container on the same
PC:

- **Bind Address**: `0.0.0.0` (all networks), or the IPv4 address of the container
  network's adapter. Only do this behind a firewall: anyone who can reach the port
  and knows the token can control your console.
- **Allowed Host Names**: the name the agent uses for this computer, e.g.
  `host.docker.internal`. Requests whose `Host` header names anything else, or
  that have no `Host` header, are refused, which protects against DNS rebinding.
  `localhost`, `127.0.0.1` and `[::1]` are always accepted.

Requests from web pages (with an `Origin` header) are refused unless the page is on
this computer.

## Tools

The tools, their argument schemas and the instructions sent to agents are defined in
[`AgentTools.json`](AgentTools.json), which is compiled into the app
(`cmake/EmbedTextFile.cmake`). Tools with `"hosts": ["app"]` are served.

| Tool | What it does |
|---|---|
| `list_programs` | Every program in the program lists (settings panels are left out). Returns `{"programs": [...], "count": N}`; each program has `identifier` (how other tools name it), `display_name`, `category` (the descriptor's category, e.g. "Pokémon LZA") and `section` (the heading it is listed under, e.g. "Shiny Hunting"; may be empty). |
| `open_program` | `{"identifier": "..."}`. Opens that program exactly as if you had picked it from the program list (its list is shown, it is selected, and its panel loads with its saved settings), on the GUI thread. Opening the program that is already open keeps it as it is. Refused, leaving the open panel as it is, for an identifier `list_programs` doesn't list, while the open program is running or stopping, and while a modal dialog box or other nested event loop is open in SerialPrograms (the error asks the agent to have the user close it; popups and modeless windows don't block it). Returns the program's status, as `program_status` does. |
| `program_status` | The open program: `identifier`, `state` (`stopped`, `running`, `stopping` or `not_ready`), `stats` (the stats text its panel shows) and `last_state_change` (UTC, e.g. `2026-11-29T10:15:00.123Z`). An error if no program is open (e.g. the Settings panel is shown). |

## Code

The MCP layer comes from upstream's draft "Agent MCP server" PR
([#1519](https://github.com/PokemonAutomation/Arduino-Source/pull/1519)); the HTTP
layer is upstream's Qt-free `Common/Cpp/HttpServer`.

| File | Purpose |
|---|---|
| `AgentServer_McpServer.*` | MCP over Streamable HTTP on an `AbstractHttpServer`: JSON-RPC, initialize handshake (protocol 2024-11-05 … 2025-11-25), sessions with an idle timeout, token/Origin/Host checks, tool-call logging. From PR #1519. |
| `AgentServer_ToolDefinitions.*` | Loads `AgentTools.json` and validates tool arguments against the schemas. From PR #1519. |
| `AgentServer_Backend.h` | **The agent backend**: the narrow interface every tool is written against, and the test seam. |
| `AgentServer_Tools.*` | The tools: arguments → backend calls → tool result. |
| `AgentServer_Service.*` | The service: `HttpServer` + MCP + tools on a backend, plus the status the GUI shows. No settings, no GUI, no Qt. |
| `AgentServer_ProgramBackend.*` | The production backend. |
| `AgentServer_Defaults.h` | The default bind address and port, shared by the service and the settings. |
| `AgentServer_RandomHex.*` | Random session IDs and access tokens. |
| `AgentServer_FakeBackend.h` | The fake backend for the tests. |
| `AgentServer_TestHarness.*`, `AgentServer_Tests.*`, `agent_mcp_client_check.py` | The tests (see below). |
| `../AgentServiceSettings.*` | The "Agent API (MCP)" Global Settings group. |
| `../AgentServiceStatusText.*` | The group's status line, rendered from the service's status. |
| `../AgentServiceManager.*` | Starts/stops the service from the settings and on app start/exit; updates the status line. |

The service serves up to 8 connections at once (`HttpServer`'s `max_connections`):
MCP clients, including the official Python SDK, open a second connection for a GET
stream while a POST is in flight, and send concurrent requests on separate
connections. Upstream's server served one connection at a time, which made the
official client fail right after `initialize`.

The production backend reads the program lists (`AllPanelLists.h`) directly for
`list_programs`: the program tracker (`Integrations/ProgramTracker.h`) only knows
the programs that are open. Everything else goes through the program tracker, as
the Discord integration does:

- `program_status` reads the open program from the tracker: the newest tracked
  program (see `ProgramBackend::program_status()` for why).
- `open_program` calls `ProgramTracker::open_program()`, which runs on the HTTP
  handler's thread-pool thread. It posts the request to the GUI thread through
  the program list the main window registers with the tracker
  (`TrackableProgramList`), and waits for the result, at most 30 s. On the GUI
  thread, the main window opens the program through its program list
  (`ProgramSelect::open_program()`), the same way a click does. The wait ends
  early if the main window closes. While a program is running or stopping, the
  request is refused both before it is posted and again on the GUI thread.
- The GUI thread opens the program only from the app's main event loop. Inside
  a nested one (a modal dialog box, a menu run with `exec()`, a native file
  dialog, `processEvents()`), the code that opened it may be using the panel
  that would be replaced, so the request is refused. A timeout gives the same
  advice, since a nested loop is the likely reason the GUI thread didn't get to
  the request. `Common/Qt/EventDepthApplication.h` (the app's
  `QApplication`) counts nested event handling, which also catches native
  dialogs that run no `QEventLoop`.

Adding a tool: add it to `AgentTools.json`, add what it needs to `AgentBackend` (and
both backends), add it to the table in `AgentServer_Tools.cpp`, and add tests.

## Tests

There are two kinds, both against the real service (HTTP, MCP, tools) running the
**fake backend** on a free loopback port. Neither needs the GUI, a console, a
controller or a capture card.

### C++ tests (run in CI)

`AgentServer_Tests.cpp` drives the service through `McpTestClient`
(`AgentServer_TestHarness.h`), a minimal MCP client over raw sockets: `initialize`,
`notifications/initialized`, `tools/list`, `tools/call`, `DELETE`, with the bearer
token, session ID and protocol-version headers, as an agent does. The tests check
the replies, the log and what the fake backend saw. Covered: the handshake and tool
list, `list_programs` (fake and real program lists), `open_program` (known,
already open, unknown, while running or stopping, and without a main window),
`program_status` (none open, state, stats and time), the token, Host (including a
missing or empty one) and Origin checks, concurrent connections, session idle
expiry, service start/restart/stop, and that `AgentTools.json` and
`AgentServer_Tools.cpp` list the same tools.

They are ordinary command-line tests (registered in
`ComputerPrograms_UnitTestRunner.cpp`), so CI runs them with the other tests. To run
only these, from the build output folder (e.g. `build/RelWithDebInfo`):

```
SerialPrograms.exe --command-line-test-mode --test-substring "AgentServer"
```

The exit code is 0 when all pass. The other command-line tests need the
`CommandLineTests` repo next to the program; these don't.

### Official MCP client check

`agent_mcp_client_check.py` connects with the official MCP Python SDK
(`pip install mcp`) and checks `initialize`, `tools/list`, `list_programs`,
`open_program` and `program_status` (including their errors), two tool calls at once, a notification and a ping during a tool call, and a second
session. It starts the app's agent test server itself:

```
python agent_mcp_client_check.py --exe <build>/SerialPrograms.exe
```

`SerialPrograms.exe --agent-api-test-server` runs the service with the fake
backend (whose `list_programs` takes 300 ms, so calls overlap) on a free loopback
port, prints `AGENT_TEST_SERVER_READY port=<port> token=<token>`, and serves until
stdin is closed or reads `quit`. No GUI is shown. To test another client by hand,
start it yourself and connect to that port. The script exits non-zero if a check
fails. It isn't run in CI yet (it needs a Python with `mcp` next to the Windows or
Linux build).

### Adding tests

For a new tool, write a function `void test_x(Logger&, ThreadPool&)` that builds an
`AgentServiceFixture`, and register it in `add_tests_AgentServer()` (or in a new
`AgentServer_Tests_<Area>.cpp` that `add_tests_AgentServer()` calls). Give the fake
backend whatever state the tool needs, and extend `agent_mcp_client_check.py` when
the official client's behaviour matters.
