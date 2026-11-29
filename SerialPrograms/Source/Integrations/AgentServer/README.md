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
| `program_status` | The open program: `identifier`, `state` (`stopped`, `running`, `stopping` or `not_ready`), `stats` (the stats text its panel shows), `last_state_change` (UTC, e.g. `2026-11-29T10:15:00.123Z`) and `last_stop`: how its latest run ended (`reason`: `finished`, `stopped` or `error`; `message`: the error, or why it finished early; `time`), or `null` while it runs and before its first run. An error if no program is open (e.g. the Settings panel is shown). |
| `start_program` | Starts the open program as its Start button does. Returns its status plus `changed`. Already running: nothing changes (`changed: false` and a `note`). Refused while it is stopping or loading, if the open program changed since the tool checked it, and when it can't start (e.g. an invalid option), with the program's reason; unlike the Start button, that shows no error box. |
| `stop_program` | Stops the open program as its Stop button does, and returns once its run has ended. Its state may still be `stopping` (with no `last_stop` yet) for a moment: `wait_for_program` shows the final state. Returns its status plus `changed`. Not running, or already stopping: nothing changes (`changed: false` and a `note`). |
| `wait_for_program` | `{"timeout_s": N}`. Returns as soon as the open program's state changes (or another program is opened), or after `timeout_s`: its status plus `changed` (`false` on a timeout, with a `note`) and `timeout_s` (the one used). At most 240 s: a larger `timeout_s` is clamped, and the result has `clamped_from`. The cap stays under the 300 s read timeout of common MCP clients; long hunts are checked on a schedule instead. |
| `get_options` | The open program's options: `{"identifier": ..., "options": {...}}`, where `options` is exactly what the program's settings save (`ProgramInstance::to_json()`): an object keyed by option name; a group of options is an object of its own options (with `"Enabled"` if it can be switched off). The console setup (controller, capture card) isn't included and can't be set. Readable while the program runs. Refused while a nested event loop runs on the GUI thread. Programs with tables can give long output. |
| `set_options` | `{"options": {...}}`: some of `get_options`' keys with new values in the same form. For a group, only the keys named change; any other value replaces the option's value. All or nothing: unknown names and rejected values (wrong type, out of range, not a choice) each give one error, naming the option (`GROUP.KEY` inside groups), and nothing changes. Changes that make the options invalid (the options' own `check_validity()`, then the program's, `ProgramInstance::check_validity()`) give one error, naming all the changed options, since the check doesn't say which option is at fault. Hidden and read-only options can be set too: the saved form doesn't say which they are. Refused while the program is running or stopping, while a nested event loop runs on the GUI thread (e.g. the Restore Defaults confirmation box, which would then wipe the change), and when no program is open. Changes are made on the GUI thread, like the user's edits: the panel shows them at once, and they are saved when the user's would be (when the panel closes or another program opens). Returns the program and the changed options, read in the same GUI-thread call. |
| `list_locations` | Every Legends Z-A travel spot, in the fast travel menu's order: exactly `{"locations": [{"slug", "display_name"}, ...]}` (the research bridge, `AgentIntegrations/ResearchBridge`, accepts nothing else). From PA's location database (`PokemonLZA::TRAVEL_SPOTS()`): each slug once, without the hyperspace entry point; `display_name` is the English in-game name, numbered where several travel spots share one ("Lumiose Sewers 1"). The slugs are the choices of the "Fast Travel To" program's (`PokemonLZA:FastTravelTo`) `DESTINATION` option, so a trip is `open_program` → `set_options {"DESTINATION": slug}` → `start_program` → `wait_for_program`: `last_stop` is `finished` ("Arrived at ...") or `error` (not in the fast travel list, or pursued by wild Pokémon). The program refuses `battle-zone-1/2/3` (its `check_validity()`, so `set_options` rejects them): the fast travel list shows all three as "Battle Zone", and `open_map_and_fly_to()` finds spots by the name it reads, so it can't tell them apart (it does tell the two Lumiose Sewers apart, by the map). They stay in the list because they are travel spots, and the research bridge's fixture has them. Static data: no backend, no GUI thread. This is the one tool that names a game: `AgentServer_Tools.cpp` includes `VideoGames/PokemonLZA/Resources/PokemonLZA_TravelSpotNames.h`, which has only the slugs and names. |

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
| `AgentServer_StateChangeSignal.*` | What `wait_for_program` waits on: each backend notifies it on state changes; the service cancels it when it stops. |
| `AgentServer_FakeBackend.h` | The fake backend for the tests. |
| `AgentServer_TestHarness.*`, `AgentServer_Tests.*`, `agent_mcp_client_check.py` | The tests (see below). |
| `../AgentServiceSettings.*` | The "Agent API (MCP)" Global Settings group. |
| `../AgentServiceStatusText.*` | The group's status line, rendered from the service's status. |
| `../AgentServiceManager.*` | Starts/stops the service from the settings and on app start/exit; updates the status line. |
| `Common/Cpp/Options/ConfigOptionChanges.*` | Changes options by name, all or nothing, with an error per rejected option (`set_options`). Qt-free. |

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
  program that is controllable (`ProgramTracker::open_program_state()`, which
  says why). `get_options` and `set_options` use the same one.
- `open_program` calls `ProgramTracker::open_program()`, which runs on the HTTP
  handler's thread-pool thread. It posts the request to the GUI thread through
  the program list the main window registers with the tracker
  (`TrackableProgramList`), and waits for the result, at most 30 s. On the GUI
  thread, the main window opens the program through its program list
  (`ProgramSelect::open_program()`), the same way a click does. The wait ends
  early if the main window closes. While a program is running or stopping, the
  request is refused both before it is posted and again on the GUI thread.
- `get_options` and `set_options` call `ProgramTracker::get_options()` and
  `set_options()`, which post to the GUI thread as `open_program` does
  (`ProgramTracker::run_on_gui_thread()`, up to 30 s), so the program can't be
  closed meanwhile, the user's edits and the agent's don't interleave, and
  `get_options` never sees a half-done change. A program that is still
  being built or already being closed isn't controllable, so it isn't the
  open program: they report that no program is open.
  Both are refused inside a nested event loop, like `open_program`: the code
  that runs it may be about to change the options too (a Restore Defaults
  confirmation box, an option's own dialog box). `get_options` returns
  `TrackableProgram::current_options()`. `set_options` runs
  `ProgramSession::set_options()`, which, under the program's lock (so it
  can't start meanwhile), refuses while the program runs or stops, and
  otherwise calls `apply_option_changes()`
  (`Common/Cpp/Options/ConfigOptionChanges.h`) with the program's own
  `check_validity()`.
  `ConfigOption::load_json()` silently ignores or clamps values it can't use,
  and there is no way to check a value without loading it, so that loads the
  changes, reads each one back (an option that doesn't then hold the value it
  was given rejects it), and checks validity. On any error, or an exception,
  it reloads, from the saved form from before, the top-level options the
  changes named and any other whose saved form changed (a listener may have
  changed it); if that still doesn't match, it reloads all of them. All of
  this runs in one GUI-thread call, so the panel (whose widgets update
  through queued calls) never shows a half-applied change. Nothing is written
  to the settings file: as with the user's edits, the panel saves its
  settings when it closes. An exception from a GUI-thread task never reaches
  Qt: `run_on_gui_thread()` turns it into the request's error.
- The GUI thread opens the program only from the app's main event loop. Inside
  a nested one (a modal dialog box, a menu run with `exec()`, a native file
  dialog, `processEvents()`), the code that opened it may be using the panel
  that would be replaced, so the request is refused. A timeout gives the same
  advice, since a nested loop is the likely reason the GUI thread didn't get to
  the request. `Common/Qt/EventDepthApplication.h` (the app's
  `QApplication`) counts nested event handling, which also catches native
  dialogs that run no `QEventLoop`.
- `start_program` and `stop_program` call `ProgramTracker::start_program()` and
  `stop_program()`, as the Discord bot's commands do, on the HTTP handler's
  thread: the program session is thread-safe, and tells its panel about the new
  state on the GUI thread. The tools check the state first (already running,
  stopping, ...), then act on the same program (its tracker id, the status's
  `program_id`); the session checks its state again under its own lock, and its
  error (e.g. invalid options, from `check_validity()`) comes back as a tool
  error. Unlike the Start button, a failed start shows no error box: it would
  block the agent's next `open_program` until the user closed it.
  `stop_program` waits for the run to end, as the Stop button does, but
  without the tracker's lock: the tracker marks the program in use, and
  `remove_program()` waits for that, so status reads, waits and the GUI thread
  aren't held up meanwhile. (The Discord bot still only reports the tracker's
  own errors, as before.)
- `last_stop` comes from `ProgramSession::run_program()`: a normal end or a
  `ProgramFinishedException` (its message) is `finished`, a cancel (Stop
  button, Discord, `stop_program`, or the panel closing) is `stopped`,
  and any other exception is `error` with the message the error box shows.
- `wait_for_program` waits on the backend's `StateChangeSignal`, which the
  program tracker's state listeners notify (the tracker subscribes to each
  program's `TrackableProgram::StateListener`s, which `ProgramSession::set_state()`
  runs). Any tracked program wakes it, so it waits on until the open program's
  id, state or `last_state_change` differ from the call's start. It never
  touches the GUI thread or holds the tracker's lock while waiting. Stopping the service cancels the signal first, so waits in flight end
  at once instead of holding up the app's exit for minutes.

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
`program_status` (none open, state, stats and time), `start_program` and
`stop_program` (start, stop, already running, already stopped, stopping,
loading, invalid options, and through the program tracker), `wait_for_program`
(a change, a program ending by itself on a "shiny" or an error with its final
stats and `last_stop`, a timeout, the cap, bad timeouts, ending when the service
stops, and a tracker state change), `get_options` and
`set_options` (round trip, partial and group updates, invalid values, unknown
names, a program-level validity rule, while running or
stopping, none open, and refused without a main window; the fake programs'
options are real `ConfigOption`s, so these run the real
`apply_option_changes()`), `list_locations` (its exact shape, every travel spot
once in menu order, the English names) and the Fast Travel To trip
(`list_locations` → `open_program` → `set_options` → `start_program` →
`wait_for_program`; a run ending with the real program's not-found and pursued
errors; unknown destinations rejected with nothing changed; the real program's
options, which refuse the Battle Zones, and its place in the real program list),
`apply_option_changes()` itself (an option that
throws while loading, and a listener that changes another option: both are
put back). The tests that track programs in the program
tracker singleton run one after another in one registered test
(`test_production_backend_with_tracker()`), the token, Host (including a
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
`open_program`, `program_status`, `get_options` and `set_options` (including their errors), `list_locations`
(its slugs against the research bridge's test fixture, and, if the bridge's Python
package can be imported, the bridge's own parser) with the Fast Travel To destination, `start_program`,
`stop_program` and `wait_for_program` (a timeout, a wait above the cap that a
concurrent `stop_program` ends, and the harmless repeats), two tool calls at once, a notification and a ping during a tool call, and a second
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
