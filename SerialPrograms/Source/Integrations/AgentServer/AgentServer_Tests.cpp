/*  Agent Server: Tests
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  Each test starts the agent service with the fake backend and talks to it
 *  through McpTestClient, as an agent would (AgentServer_TestHarness.h).
 *
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>
#include <QKeyEvent>
#include "Common/Cpp/Concurrency/AsyncTask.h"
#include "Common/Cpp/Concurrency/ThreadPool.h"
#include "Common/Cpp/Filesystem/FileIO.h"
#include "Common/Cpp/Filesystem/Filesystem.h"
#include "Common/Cpp/Json/JsonObject.h"
#include "Common/Cpp/Json/JsonTools.h"
#include "Common/Cpp/Json/JsonValue.h"
#include "Common/Cpp/Options/BatchOption.h"
#include "Common/Cpp/Options/ConfigOptionChanges.h"
#include "Common/Cpp/Options/SimpleIntegerOption.h"
#include "Common/Cpp/ScopeExit.h"
#include "Common/Cpp/TestRunners/UnitTestDatabase.h"
#include "CommonFramework/AudioPipeline/AudioFeed.h"
#include "CommonFramework/Exceptions/ProgramFinishedException.h"
#include "CommonFramework/ImageTypes/ImageRGB32.h"
#include "CommonFramework/Logging/Logger.h"
#include "CommonFramework/VideoPipeline/VideoFeed.h"
#include "ControllerInput/ControllerInput.h"
#include "ControllerInput/Gamepad/GlobalGamepadTracker.h"
#include "ControllerInput/Keyboard/GlobalKeyboardHidTracker.h"
#include "ControllerInput/Keyboard/KeyboardInput_State.h"
#include "Integrations/ProgramTracker.h"
#include "NintendoSwitch/Controllers/NintendoSwitch_ControllerButtons.h"
#include "Pokemon/Pokemon_BoxCursor.h"
#include "Pokemon/Pokemon_CollectedPokemonInfo.h"
#include "VideoGames/PokemonLZA/Programs/PokemonLZA_BoxSorter.h"
#include "VideoGames/PokemonLZA/Programs/PokemonLZA_FastTravelTo.h"
#include "AgentServer_ConsoleTools.h"
#include "AgentServer_DefaultConsole.h"
#include "AgentServer_InputControl.h"
#include "AgentServer_InputSteps.h"
#include "AgentServer_BoxCatalogue.h"
#include "AgentServer_ProgramBackend.h"
#include "AgentServer_RandomHex.h"
#include "AgentServer_TestHarness.h"
#include "AgentServer_Tests.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;


//  AgentServer_TestBoxCatalogue.json, compiled in (see CMakeLists.txt).
const std::string& test_box_catalogue_json_text();



namespace{


json initialize_message(){
    return {
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "initialize"},
        {"params", {
            {"protocolVersion", "2025-06-18"},
            {"capabilities", json::object()},
            {"clientInfo", {{"name", "agent-server-test"}, {"version", "1.0"}}},
        }},
    };
}

std::string result_text(const json& result){
    if (result["content"].empty() || !result["content"][0].contains("text")){
        return "";
    }
    return result["content"][0]["text"].get<std::string>();
}



//  Every "app" tool in AgentTools.json is implemented, and nothing else is.
void test_tool_definitions_match_implementations(Logger&, ThreadPool&){
    std::vector<std::string> defined;
    for (const AgentToolDefinition& tool : app_tool_definitions().tools()){
        defined.emplace_back(tool.name);
        test_check(!tool.description.empty(), tool.name + " has no description.");
        test_check(
            tool.input_schema.is_object() && tool.input_schema.value("type", "") == "object",
            tool.name + "'s inputSchema must be an object schema."
        );
    }
    std::sort(defined.begin(), defined.end());
    std::vector<std::string> implemented = AgentTools::implemented_tools();
    test_check(
        defined == implemented,
        "AgentTools.json defines " + json(defined).dump() + " but AgentServer_Tools.cpp implements " + json(implemented).dump()
    );
    test_check(!app_tool_definitions().instructions().empty(), "AgentTools.json has no instructions.");
}


//  ProgramFinishedException must keep the message it was constructed with,
//  or last_stop.message and the finish notification come out empty.
void test_program_finished_exception_message(Logger&, ThreadPool&){
    test_check(
        ProgramFinishedException("Arrived at Route 1").message() == "Arrived at Route 1",
        "ProgramFinishedException lost its message."
    );
}


//  The default console is ConsoleSetup JSON (GameConsole/Framework/ConsoleSystemOption.h).
//  A device is chosen when its entry under the interface / source type is non-empty.
void test_default_console_devices(Logger&, ThreadPool&){
    JsonValue chosen = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"Live Gamer Ultra-Video\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Speakers (Realtek)\","
        "  \"OutputDevice\": \"Default\", \"Volume\": 0.8},"
        " \"Overlay\": {},"
        " \"Controller\": {\"EnableInput\": true, \"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"COM8\"}}"
    );
    test_check(console_controller_is_set(chosen), "A controller with an interface and a port should be set.");
    test_check(console_video_is_set(chosen), "A camera with a device name should be set.");
    test_check(console_audio_is_set(chosen), "An audio input with a device name should be set.");

    JsonObject devices = console_setup_devices(chosen);
    test_check(devices.size() == 3, "Only the controller, the video and the audio device should be carried over.");
    test_check(devices.get_value("Controller") != nullptr, "The controller was not carried over.");
    test_check(devices.get_value("Video") != nullptr, "The capture card was not carried over.");
    test_check(devices.get_value("Audio") != nullptr, "The audio input was not carried over.");
    test_check(devices.get_value("Overlay") == nullptr, "The overlay should never be carried over.");

    //  Audio from a file also counts as chosen.
    JsonValue audio_file = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_File\", \"InputSource_File\": \"C:/bgm.wav\"}}"
    );
    test_check(console_audio_is_set(audio_file), "An audio input from a file should be set.");

    //  Nothing chosen: the controller entry is empty, the video source is None and the audio source is None.
    JsonValue unchosen = parse_json(
        "{\"Video\": {\"SourceType\": \"None\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_None\"},"
        " \"Controller\": {\"EnableInput\": true, \"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"\"}}"
    );
    test_check(!console_controller_is_set(unchosen), "An empty device entry is not a chosen controller.");
    test_check(!console_video_is_set(unchosen), "Source type None is not a chosen capture card.");
    test_check(!console_audio_is_set(unchosen), "Input source None is not a chosen audio input.");
    test_check(console_setup_devices(unchosen).size() == 0, "An unchosen setup has no devices to carry over.");

    //  A source type named but with no device named is not chosen either.
    JsonValue audio_empty = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"\"}}"
    );
    test_check(!console_audio_is_set(audio_empty), "A named-but-empty audio device is not chosen.");

    //  No keys at all.
    test_check(!console_controller_is_set(JsonValue()), "An empty JSON value has no controller.");
    test_check(!console_video_is_set(parse_json("{}")), "An empty object has no capture card.");
    test_check(!console_audio_is_set(parse_json("{}")), "An empty object has no audio input.");
}

//  The line the settings page shows for the stored default console.
//  Each of the three devices is named when set, and the ones that are not set are named as missing.
void test_default_console_line(Logger&, ThreadPool&){
    test_check(describe_default_console(JsonValue()) == "Default console: none", "An empty default should read as none.");
    test_check(
        describe_default_console(parse_json(
            "{\"Video\": {\"SourceType\": \"None\"},"
            " \"Audio\": {\"InputSourceType\": \"InputSource_None\"},"
            " \"Controller\": {\"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"\"}}"
        )) == "Default console: none",
        "An unchosen default should read as none."
    );

    JsonValue chosen = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"Live Gamer Ultra-Video\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Speakers (Realtek)\","
        "  \"OutputDevice\": \"Default\", \"Volume\": 0.8},"
        " \"Controller\": {\"EnableInput\": true, \"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"COM8\"}}"
    );
    test_check(
        describe_default_console(chosen)
            == "Default console: controller Serial: PABotBase2 (COM8), capture card Camera (Live Gamer Ultra-Video), audio device (Speakers (Realtek))",
        "All three devices should be named."
    );

    JsonValue controller_only = parse_json(
        "{\"Controller\": {\"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"COM8\"}}"
    );
    test_check(
        describe_default_console(controller_only) == "Default console: controller Serial: PABotBase2 (COM8), no capture card, no audio",
        "A capture card and audio that are not set should be named as missing."
    );

    JsonValue video_only = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"Live Gamer Ultra-Video\"}}"
    );
    test_check(
        describe_default_console(video_only) == "Default console: no controller, capture card Camera (Live Gamer Ultra-Video), no audio",
        "A controller and audio that are not set should be named as missing."
    );

    //  Audio from a file is named as a file, an audio device as a device.
    JsonValue audio_file_only = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_File\", \"InputSource_File\": \"C:/bgm.wav\"}}"
    );
    test_check(
        describe_default_console(audio_file_only) == "Default console: no controller, no capture card, audio file (C:/bgm.wav)",
        "An audio file should be named as a file."
    );

    JsonValue audio_device_only = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Speakers (Realtek)\","
        "  \"OutputDevice\": \"Default\", \"Volume\": 0.8}}"
    );
    test_check(
        describe_default_console(audio_device_only) == "Default console: no controller, no capture card, audio device (Speakers (Realtek))",
        "An audio device should be named as a device."
    );
}

//  Filling a program's console setup from the stored default console.
void test_default_console_fill(Logger&, ThreadPool&){
    JsonValue chosen = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"camera-1\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Speakers (Realtek)\","
        "  \"OutputDevice\": \"Default\", \"Volume\": 0.8},"
        " \"Controller\": {\"Interface\": \"Serial: PABotBase2\", \"Serial: PABotBase2\": \"COM3\"}}"
    );

    JsonObject all = missing_console_devices(parse_json("{}"), chosen);
    test_check(
        all.size() == 3 && all.get_value("Controller") != nullptr && all.get_value("Video") != nullptr && all.get_value("Audio") != nullptr,
        "A program with no devices chosen should get all three from the default."
    );

    JsonValue program_video = parse_json("{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"camera-2\"}}");
    JsonObject controller_and_audio = missing_console_devices(program_video, chosen);
    test_check(
        controller_and_audio.size() == 2 && controller_and_audio.get_value("Controller") != nullptr && controller_and_audio.get_value("Audio") != nullptr,
        "A program that chose a capture card should only get the default's controller and audio."
    );

    JsonValue program_controller = parse_json(
        "{\"Controller\": {\"Interface\": \"Serial: PABotBase\", \"Serial: PABotBase\": \"COM1\"}}"
    );
    JsonObject video_and_audio = missing_console_devices(program_controller, chosen);
    test_check(
        video_and_audio.size() == 2 && video_and_audio.get_value("Video") != nullptr && video_and_audio.get_value("Audio") != nullptr,
        "A program that chose a controller should only get the default's capture card and audio."
    );

    //  A program with its own audio input is left alone, whether device or file.
    JsonValue program_audio_device = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Headset\"}}"
    );
    JsonObject controller_and_video = missing_console_devices(program_audio_device, chosen);
    test_check(
        controller_and_video.size() == 2 && controller_and_video.get_value("Controller") != nullptr && controller_and_video.get_value("Video") != nullptr,
        "A program that chose its own audio should only get the default's controller and capture card."
    );
    test_check(
        missing_console_devices(program_audio_device, chosen).get_value("Audio") == nullptr,
        "A program that chose its own audio should keep it."
    );

    JsonValue program_audio_file = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_File\", \"InputSource_File\": \"C:/own.wav\"}}"
    );
    test_check(
        missing_console_devices(program_audio_file, chosen).get_value("Audio") == nullptr,
        "A program that chose its own audio file should keep it."
    );

    //  An explicit "none" audio input is still unset, so it is filled.
    JsonValue program_audio_none = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"camera-2\"},"
        " \"Controller\": {\"Interface\": \"Serial: PABotBase\", \"Serial: PABotBase\": \"COM1\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_None\"}}"
    );
    test_check(
        missing_console_devices(program_audio_none, chosen).get_value("Audio") != nullptr,
        "A program with no audio input should get the default's audio."
    );

    //  When a program already has two of the three, the default supplies exactly one.
    JsonValue program_video_and_audio = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"camera-2\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Headset\"}}"
    );
    test_check(
        missing_console_devices(program_video_and_audio, chosen).size() == 1 && missing_console_devices(program_video_and_audio, chosen).get_value("Controller") != nullptr,
        "A program with its own capture card and audio should only get the default's controller."
    );
    JsonValue program_audio_and_controller = parse_json(
        "{\"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Headset\"},"
        " \"Controller\": {\"Interface\": \"Serial: PABotBase\", \"Serial: PABotBase\": \"COM1\"}}"
    );
    test_check(
        missing_console_devices(program_audio_and_controller, chosen).size() == 1 && missing_console_devices(program_audio_and_controller, chosen).get_value("Video") != nullptr,
        "A program with its own audio and controller should only get the default's capture card."
    );

    JsonValue program_all = parse_json(
        "{\"Video\": {\"SourceType\": \"Camera\", \"Camera\": \"camera-2\"},"
        " \"Audio\": {\"InputSourceType\": \"InputSource_Device\", \"InputSource_Device\": \"Headset\"},"
        " \"Controller\": {\"Interface\": \"Serial: PABotBase\", \"Serial: PABotBase\": \"COM1\"}}"
    );
    test_check(
        missing_console_devices(program_all, chosen).empty(),
        "A program with all devices chosen should be left alone."
    );

    test_check(
        missing_console_devices(parse_json("{}"), JsonValue()).empty(),
        "An empty default should change nothing."
    );
    test_check(
        missing_console_devices(parse_json("{}"), parse_json(
            "{\"Video\": {\"SourceType\": \"None\"}, \"Audio\": {\"InputSourceType\": \"InputSource_None\"}, \"Controller\": {}}"
        )).empty(),
        "A default with no devices chosen should change nothing."
    );

    //  The default's whole audio object is copied, so its other fields come along.
    const JsonValue* audio_value = all.get_value("Audio");
    const JsonObject* audio_obj = audio_value != nullptr ? audio_value->to_object() : nullptr;
    test_check(
        audio_obj != nullptr && audio_obj->get_string("OutputDevice") != nullptr,
        "The default's whole audio object should be copied, not just its device name."
    );
}


//  initialize, notifications/initialized, tools/list, ping, DELETE.
void test_handshake_and_tool_list(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();

    test_check(!fixture.service.status().agent_connected, "An agent is reported before any connected.");

    json init = client.initialize("handshake-test");
    test_check(init["protocolVersion"] == "2025-06-18", "The requested protocol version was not accepted: " + init.dump());
    test_check(init["serverInfo"]["name"] == "pokemon-automation", "Wrong server name: " + init.dump());
    test_check(init["capabilities"].contains("tools"), "The tools capability is missing: " + init.dump());
    test_check(
        init["instructions"].is_string() && init["instructions"].get<std::string>().find("list_programs") != std::string::npos,
        "The instructions don't mention list_programs."
    );

    AgentServiceStatus status = fixture.service.status();
    test_check(status.agent_connected, "The status doesn't show the connected agent.");
    test_check(status.agent_name.find("handshake-test") != std::string::npos, "The status has the wrong agent name: " + status.agent_name);

    json tools = client.list_tools();
    auto list_programs = std::find_if(tools.begin(), tools.end(), [](const json& tool){
        return tool.value("name", "") == "list_programs";
    });
    test_check(list_programs != tools.end(), "tools/list has no list_programs: " + tools.dump());
    test_check(!(*list_programs)["description"].get<std::string>().empty(), "list_programs has no description.");
    test_check((*list_programs)["inputSchema"]["type"] == "object", "list_programs has no object inputSchema.");

    HttpReply ping = client.post({{"jsonrpc", "2.0"}, {"id", 50}, {"method", "ping"}});
    test_check(ping.status == 200 && ping.json_body()["result"] == json::object(), "ping failed: " + ping.body);

    HttpReply unknown = client.post({{"jsonrpc", "2.0"}, {"id", 51}, {"method", "no/such/method"}});
    test_check(
        unknown.status == 200 && unknown.json_body()["error"]["code"] == -32601,
        "An unknown method should get \"method not found\": " + unknown.body
    );

    std::string session = client.session_id();
    client.end_session();
    test_check(!fixture.service.status().agent_connected, "The agent is still shown as connected after DELETE.");

    McpTestClient stale = fixture.make_client();
    stale.headers["mcp-session-id"] = session;
    HttpReply reply = stale.post({{"jsonrpc", "2.0"}, {"id", 52}, {"method", "tools/list"}});
    test_check(reply.status == 404, "An ended session should get 404, got " + std::to_string(reply.status));
}


//  list_programs returns the backend's programs; calls are logged and shown.
void test_list_programs(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    json result = client.call_tool("list_programs");
    test_check(!result["isError"].get<bool>(), "list_programs failed: " + result.dump());
    test_check(fixture.backend.list_programs_calls == 1, "The backend was not asked exactly once.");

    const json& structured = result["structuredContent"];
    std::vector<AgentProgramInfo> expected = fixture.backend.list_programs();  //  call #2
    test_check(structured["count"] == expected.size(), "Wrong count: " + structured.dump());
    test_check(structured["programs"].size() == expected.size(), "Wrong number of programs: " + structured.dump());
    for (size_t c = 0; c < expected.size(); c++){
        const json& program = structured["programs"][c];
        test_check(
            program["identifier"] == expected[c].identifier &&
            program["display_name"] == expected[c].display_name &&
            program["category"] == expected[c].category &&
            program["section"] == expected[c].section,
            "Program " + std::to_string(c) + " doesn't match the backend: " + program.dump()
        );
    }
    test_check(json::parse(result_text(result)) == structured, "The text content doesn't match structuredContent.");

    test_check(fixture.logger.contains("[AgentServer] Tool call: list_programs {}"), "The tool call was not logged.");
    AgentServiceStatus status = fixture.service.status();
    test_check(status.last_action == "list_programs" && !status.last_action_failed, "The status doesn't show the last action.");
    test_check(!status.last_action_time.empty() && status.tool_calls == 1, "The status has no time or count of the last action.");

    //  Invalid arguments are rejected before the backend is asked, and still logged.
    json bad = client.call_tool("list_programs", {{"verbose", true}});
    test_check(bad["isError"].get<bool>(), "Unknown arguments were accepted: " + bad.dump());
    test_check(result_text(bad).find("unknown argument") != std::string::npos, "Unclear error: " + result_text(bad));
    test_check(fixture.backend.list_programs_calls == 2, "The backend was asked despite invalid arguments.");
    test_check(fixture.logger.contains("[AgentServer] Tool call: list_programs {\"verbose\":true}"), "The rejected call was not logged.");
    test_check(fixture.service.status().last_action_failed, "The status doesn't show that the last action failed.");

    //  An unknown tool is a JSON-RPC error.
    HttpReply unknown = client.post({
        {"jsonrpc", "2.0"}, {"id", 60}, {"method", "tools/call"},
        {"params", {{"name", "no_such_tool"}, {"arguments", json::object()}}},
    });
    test_check(
        unknown.status == 200 && unknown.json_body()["error"]["code"] == -32602,
        "An unknown tool should get \"invalid params\": " + unknown.body
    );
}


//  The production backend through MCP: the app's real program lists.
void test_list_programs_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());

    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    json result = client.call_tool("list_programs");
    test_check(!result["isError"].get<bool>(), "list_programs failed: " + result.dump());

    const json& programs = result["structuredContent"]["programs"];
    test_check(programs.size() > 50, "Too few programs: " + std::to_string(programs.size()));
    std::set<std::string> identifiers;
    bool found_bench_sit = false;
    for (const json& program : programs){
        std::string identifier = program["identifier"].get<std::string>();
        test_check(!identifier.empty() && !program["display_name"].get<std::string>().empty(), "A program has no identifier or name: " + program.dump());
        test_check(identifiers.insert(identifier).second, "Duplicate identifier: " + identifier);
        test_check(!identifier.ends_with(":GlobalSettings"), "A settings panel is listed: " + identifier);
        if (identifier == "PokemonLZA:ShinyHunt-BenchSit"){
            found_bench_sit = true;
            test_check(program["display_name"] == "Bench Sit" && program["section"] == "Shiny Hunting", "Bench Sit is listed wrong: " + program.dump());
        }
    }
    test_check(found_bench_sit, "Bench Sit is not listed.");
}


const std::string BENCH_SIT = "PokemonLZA:ShinyHunt-BenchSit";
const std::string BOX_SORTER = FAKE_BOX_SORTER;

//  Calls a tool that must succeed; returns its structuredContent.
json call_ok(McpTestClient& client, const std::string& tool, const json& arguments = json::object()){
    json result = client.call_tool(tool, arguments);
    test_check(!result["isError"].get<bool>(), tool + " failed: " + result.dump());
    test_check(json::parse(result_text(result)) == result["structuredContent"], tool + ": the text content doesn't match structuredContent.");
    return result["structuredContent"];
}

//  Calls a tool that must fail with an error containing `expected`.
void call_fails(McpTestClient& client, const std::string& tool, const json& arguments, const std::string& expected){
    json result = client.call_tool(tool, arguments);
    test_check(result["isError"].get<bool>(), tool + " should have failed: " + result.dump());
    test_check(result_text(result).find(expected) != std::string::npos, tool + ": expected an error with \"" + expected + "\", got: " + result_text(result));
}

//  A program status from open_program or program_status.
void check_status(const json& status, const std::string& identifier, const std::string& state, const std::string& stats){
    test_check(status["identifier"] == identifier, "Wrong program: " + status.dump());
    test_check(status["state"] == state, "Wrong state: " + status.dump());
    test_check(status["stats"] == stats, "Wrong stats: " + status.dump());
    std::string time = status["last_state_change"].get<std::string>();
    test_check(
        time.size() == 24 && time[10] == 'T' && time[19] == '.' && time.back() == 'Z',
        "last_state_change isn't a UTC time in milliseconds: " + time
    );
}


//  open_program opens a known program, which then is the open program.
void test_open_program(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    check_status(call_ok(client, "open_program", {{"identifier", BENCH_SIT}}), BENCH_SIT, "stopped", "");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "stopped", "");
    test_check(fixture.logger.contains("[AgentServer] Tool call: open_program {\"identifier\":\"" + BENCH_SIT + "\"}"), "The open was not logged.");

    //  Opening the open program again keeps it as it is.
    fixture.backend.set_program_stats("Sits: 3");
    check_status(call_ok(client, "open_program", {{"identifier", BENCH_SIT}}), BENCH_SIT, "stopped", "Sits: 3");

    //  Opening another program replaces it.
    check_status(call_ok(client, "open_program", {{"identifier", BOX_SORTER}}), BOX_SORTER, "stopped", "");
    check_status(call_ok(client, "program_status"), BOX_SORTER, "stopped", "");
    test_check(fixture.backend.open_program_calls == 3, "The backend was not asked to open 3 times.");

    //  The identifier is required.
    call_fails(client, "open_program", json::object(), "identifier");
}


//  An unknown identifier is refused before the backend is asked; the open
//  program stays open.
void test_open_program_unknown(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    call_fails(client, "open_program", {{"identifier", "NoSuchGame:NoSuchProgram"}}, "unknown program identifier 'NoSuchGame:NoSuchProgram'");
    call_fails(client, "program_status", json::object(), "no program is open");

    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    call_fails(client, "open_program", {{"identifier", "bench sit"}}, "unknown program identifier 'bench sit'");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "stopped", "");
    test_check(fixture.backend.open_program_calls == 1, "The backend was asked to open an unknown program.");
}


//  While the open program is running or stopping, opening another is refused
//  and the open program stays open.
void test_open_program_while_running(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    fixture.backend.set_program_state(ProgramState::RUNNING);
    call_fails(client, "open_program", {{"identifier", BOX_SORTER}}, "program '" + BENCH_SIT + "' is running; stop it first");
    call_fails(client, "open_program", {{"identifier", BENCH_SIT}}, "program '" + BENCH_SIT + "' is running; stop it first");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "running", "");

    fixture.backend.set_program_state(ProgramState::STOPPING);
    call_fails(client, "open_program", {{"identifier", BOX_SORTER}}, "program '" + BENCH_SIT + "' is stopping; wait until it has stopped");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "stopping", "");

    fixture.backend.set_program_state(ProgramState::STOPPED);
    check_status(call_ok(client, "open_program", {{"identifier", BOX_SORTER}}), BOX_SORTER, "stopped", "");

    //  A program that isn't ready yet doesn't block opening another.
    fixture.backend.set_program_state(ProgramState::NOT_READY);
    check_status(call_ok(client, "open_program", {{"identifier", BENCH_SIT}}), BENCH_SIT, "stopped", "");
}


//  program_status reports the open program's state, stats and last state
//  change, and an error when no program is open.
void test_program_status(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    call_fails(client, "program_status", json::object(), "no program is open; open one with open_program");
    call_fails(client, "program_status", {{"verbose", true}}, "unknown argument");

    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    std::string opened = call_ok(client, "program_status")["last_state_change"].get<std::string>();

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    fixture.backend.set_program_state(ProgramState::RUNNING);
    fixture.backend.set_program_stats("Sits: 12, Shinies: 1");
    json status = call_ok(client, "program_status");
    check_status(status, BENCH_SIT, "running", "Sits: 12, Shinies: 1");
    test_check(status["last_state_change"].get<std::string>() > opened, "last_state_change didn't move on: " + status.dump());
}


//  A program as the program tracker sees it.
class TrackedTestProgram : public TrackableProgram{
public:
    TrackedTestProgram(std::string identifier, ProgramState state)
        : m_identifier(std::move(identifier))
        , m_state(state)
        , m_last_state_change(current_time())
        , m_id(ProgramTracker::instance().add_program(*this))
    {
        ProgramTracker::instance().set_controllable(m_id, true);
    }
    ~TrackedTestProgram(){
        ProgramTracker::instance().set_controllable(m_id, false);
        ProgramTracker::instance().remove_program(m_id);
    }
    virtual void add_state_listener(StateListener& listener) override{
        m_state_listeners.add(listener);
    }
    virtual void remove_state_listener(StateListener& listener) override{
        m_state_listeners.remove(listener);
    }
    virtual const std::string& identifier() const override{ return m_identifier; }
    virtual WallClock last_state_change() const override{ return m_last_state_change.load(); }
    virtual ProgramState current_state() const override{ return m_state.load(); }
    virtual std::string current_stats() const override{ return "Sits: 7"; }
    //  ProgramTracker::tracking_state() reads this last, after the state and
    //  last_state_change, so a change made when status_reads goes up comes
    //  after the status was read. The command-line tests have no GUI and no
    //  Discord, so only the agent's tools read the tracker.
    virtual std::optional<ProgramStop> last_stop() const override{
        status_reads++;
        return std::nullopt;
    }
    virtual std::string async_start(const PreStartCheck& check) override{
        start_calls++;
        if (start_error.empty() && check){
            return check(start_options);
        }
        return start_error;
    }
    virtual std::string async_stop() override{
        stop_calls++;
        while (hold_stop){
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return "";
    }

    uint64_t id() const{ return m_id; }

    //  Its state changing, as its program session would report it.
    void set_state(ProgramState state){
        m_last_state_change.store(current_time());
        m_state.store(state);
        m_state_listeners.run_method(&StateListener::on_state_changed);
    }

    std::string start_error;        //  what async_start() returns
    JsonValue start_options;        //  the options async_start()'s check sees
    std::atomic<bool> hold_stop{false};     //  async_stop() waits while it is true
    std::atomic<size_t> start_calls{0};
    std::atomic<size_t> stop_calls{0};
    mutable std::atomic<size_t> status_reads{0};
    //  Not reached: the tests have no GUI thread to read or change them on.
    virtual JsonValue current_options() const override{ return JsonValue(); }
    virtual std::string set_options(const JsonObject&, std::vector<std::string>&) override{
        return "the test program's options can't be changed";
    }

private:
    const std::string m_identifier;
    std::atomic<ProgramState> m_state;
    std::atomic<WallClock> m_last_state_change;
    ListenerSet<StateListener> m_state_listeners;
    const uint64_t m_id;
};


//  The production backend, through the program tracker, without a main window
//  (as in these tests): opening is refused clearly, and program_status shows
//  the newest tracked program. Uses the tracker singleton, so it runs in
//  test_production_backend_with_tracker(), not on its own.
void test_open_program_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());

    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    call_fails(client, "open_program", {{"identifier", BENCH_SIT}}, "the program list isn't shown");
    call_fails(client, "open_program", {{"identifier", "NoSuchGame:NoSuchProgram"}}, "unknown program identifier");
    call_fails(client, "program_status", json::object(), "no program is open");

    {
        TrackedTestProgram open(BENCH_SIT, ProgramState::RUNNING);
        check_status(call_ok(client, "program_status"), BENCH_SIT, "running", "Sits: 7");
        {
            //  A panel replacing it: the new program is tracked first.
            TrackedTestProgram opening(BOX_SORTER, ProgramState::STOPPED);
            check_status(call_ok(client, "program_status"), BOX_SORTER, "stopped", "Sits: 7");
        }
        check_status(call_ok(client, "program_status"), BENCH_SIT, "running", "Sits: 7");
    }
    call_fails(client, "program_status", json::object(), "no program is open");
}


//  Requests without the right bearer token are rejected; the token is never logged.
void test_bearer_token(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);

    const std::vector<std::string> bad_authorizations{
        "",                                     //  no header
        "Bearer wrong-token",
        "Bearer " + TEST_ACCESS_TOKEN + "x",
        TEST_ACCESS_TOKEN,                      //  no "Bearer"
        "Basic " + TEST_ACCESS_TOKEN,
    };
    for (const std::string& authorization : bad_authorizations){
        McpTestClient client = fixture.make_client();
        client.headers["authorization"] = authorization;
        HttpReply reply = client.post(initialize_message());
        test_check(reply.status == 401, "Authorization \"" + authorization + "\" got HTTP " + std::to_string(reply.status) + ", not 401.");
    }
    test_check(!fixture.service.status().agent_connected, "A rejected request started a session.");

    McpTestClient client = fixture.make_client();
    client.initialize();
    client.call_tool("list_programs");
    test_check(fixture.backend.list_programs_calls == 1, "The backend was asked the wrong number of times.");

    for (const std::string& line : fixture.logger.lines()){
        test_check(line.find(TEST_ACCESS_TOKEN) == std::string::npos, "The access token was logged: " + line);
    }
}


//  The Host header must name this machine or an allowed host (DNS rebinding).
void test_host_check(Logger& logger, ThreadPool& thread_pool){
    AgentServiceConfig config = AgentServiceFixture::default_config();
    config.mcp.allowed_hosts = {"host.docker.internal"};
    AgentServiceFixture fixture(logger, thread_pool, config);
    std::string port = std::to_string(fixture.port());

    for (const std::string& host : {
        std::string("evil.example"),
        "evil.example:" + port,
        std::string("other.internal"),
        "127.0.0.1.evil.example:" + port,
        std::string("host.docker.internal.evil.example"),
    }){
        McpTestClient client = fixture.make_client();
        client.headers["host"] = host;
        HttpReply reply = client.post(initialize_message());
        test_check(reply.status == 403, "Host \"" + host + "\" got HTTP " + std::to_string(reply.status) + ", not 403.");
    }

    for (const std::string& host : {
        "host.docker.internal:" + port,
        std::string("HOST.Docker.Internal"),
        "localhost:" + port,
        "[::1]:" + port,
    }){
        McpTestClient client = fixture.make_client();
        client.headers["host"] = host;
        client.initialize();
        client.call_tool("list_programs");
    }

    //  Without the allow-list entry, the alias is refused.
    AgentServiceFixture plain(logger, thread_pool);
    McpTestClient client = plain.make_client();
    client.headers["host"] = "host.docker.internal:" + std::to_string(plain.port());
    HttpReply reply = client.post(initialize_message());
    test_check(reply.status == 403, "A host that is not allowed got HTTP " + std::to_string(reply.status) + ", not 403.");
}


//  Requests from web pages (Origin header) are rejected unless from this machine.
void test_origin_check(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);

    for (const char* origin : {"http://evil.example", "https://evil.example:443", "null", "http://localhost.evil.example"}){
        McpTestClient client = fixture.make_client();
        client.headers["origin"] = origin;
        HttpReply reply = client.post(initialize_message());
        test_check(reply.status == 403, std::string("Origin \"") + origin + "\" got HTTP " + std::to_string(reply.status) + ", not 403.");
    }
    test_check(fixture.backend.list_programs_calls == 0, "A rejected request reached the backend.");

    for (const char* origin : {"http://localhost:6274", "http://127.0.0.1"}){
        McpTestClient client = fixture.make_client();
        client.headers["origin"] = origin;
        client.initialize();
    }
}


//  A second connection is served while another one is open and busy, as MCP
//  clients that keep a connection open (or open a GET stream) need.
void test_concurrent_connections(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);

    TestConnection idle(thread_pool);
    idle.connect(fixture.port());
    //  Headers promise a body that never comes, so this connection stays open.
    idle.send_all(
        "POST /mcp HTTP/1.1\r\n"
        "Host: 127.0.0.1\r\n"
        "Content-Length: 100\r\n"
        "\r\n"
        "{"
    );

    McpTestClient client = fixture.make_client();
    client.initialize();
    json result = client.call_tool("list_programs");
    test_check(!result["isError"].get<bool>(), "list_programs failed next to an open connection.");
}


//  Start, restart with new settings, stop; bad settings are refused.
void test_service_lifecycle(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    FakeAgentBackend backend;
    AgentService service(log, thread_pool, backend);

    AgentServiceStatus status = service.status();
    test_check(!status.listening && status.error.empty(), "A new service should be off.");

    AgentServiceConfig config = AgentServiceFixture::default_config();
    config.mcp.access_token = "";
    test_check(!service.start(config).empty(), "A start without a token was accepted.");
    status = service.status();
    test_check(!status.listening && !status.error.empty(), "The status doesn't show why it didn't start.");

    config = AgentServiceFixture::default_config();
    config.bind_address = "not-an-address";
    test_check(!service.start(config).empty(), "An invalid bind address was accepted.");
    test_check(!service.status().listening, "The service listens after a failed start.");

    config = AgentServiceFixture::default_config();
    start_on_free_port(service, config);
    status = service.status();
    test_check(status.listening && status.port != 0 && status.error.empty(), "The status doesn't show the service listening.");
    McpTestClient first(thread_pool, status.port, TEST_ACCESS_TOKEN);
    first.initialize();

    //  Restart with a new token: the old one stops working.
    const std::string new_token = "agent-server-test-second-token";
    config.mcp.access_token = new_token;
    start_on_free_port(service, config);
    uint16_t port = service.status().port;
    McpTestClient old_token(thread_pool, port, TEST_ACCESS_TOKEN);
    test_check(old_token.post(initialize_message()).status == 401, "The old token still works after a restart.");
    McpTestClient new_client(thread_pool, port, new_token);
    new_client.initialize();
    test_check(service.status().agent_connected, "The restarted service doesn't show the agent.");

    service.stop();
    status = service.status();
    test_check(!status.listening && !status.agent_connected && status.error.empty(), "The status doesn't show the service off.");
    bool refused = false;
    try{
        McpTestClient after_stop(thread_pool, port, new_token);
        after_stop.post(initialize_message());
    }catch (const std::exception&){
        refused = true;
    }
    test_check(refused, "The service still answers after stop().");
}


//  A request without a Host header, or with an empty one, is refused.
void test_missing_host(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);

    McpTestClient client = fixture.make_client();
    client.headers["host"] = "";        //  leaves the header out
    HttpReply reply = client.post(initialize_message());
    test_check(reply.status == 400, "A request without Host got HTTP " + std::to_string(reply.status) + ", not 400.");

    std::string body = initialize_message().dump();
    TestConnection connection(thread_pool);
    connection.connect(fixture.port());
    connection.send_all(
        "POST /mcp HTTP/1.1\r\n"
        "Host:\r\n"
        "Authorization: Bearer " + TEST_ACCESS_TOKEN + "\r\n"
        "Content-Type: application/json\r\n"
        "Connection: close\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "\r\n" + body
    );
    std::string raw = connection.receive_until_closed();
    test_check(raw.starts_with("HTTP/1.1 400"), "A request with an empty Host got: " + raw.substr(0, raw.find("\r\n")));
    test_check(!fixture.service.status().agent_connected, "A refused request started a session.");
}


//  A session with no requests for longer than the idle timeout ends: the agent
//  is no longer shown as connected, and the session ID is no longer accepted.
//  Idle times are measured with a clock the test advances, so a request that
//  waits in the server's queue under load can't end the session early.
void test_idle_session_expiry(Logger& logger, ThreadPool& thread_pool){
    const std::chrono::minutes idle_timeout(10);
    //  Read on the server's threads, advanced by the test.
    std::atomic<std::chrono::steady_clock::rep> clock_ticks{0};
    auto advance_clock = [&](std::chrono::steady_clock::duration duration){
        clock_ticks += duration.count();
    };

    AgentServiceConfig config = AgentServiceFixture::default_config();
    config.mcp.session_idle_timeout = idle_timeout;
    config.mcp.session_clock = [&]{
        return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(clock_ticks.load()));
    };
    AgentServiceFixture fixture(logger, thread_pool, config);

    McpTestClient client = fixture.make_client();
    client.initialize("idle-test");
    AgentServiceStatus status = fixture.service.status();
    test_check(status.agent_connected && !status.agent_last_seen.empty(), "The status doesn't show the agent and when it was seen.");

    //  Requests keep the session alive: together they span several
    //  timeouts, so the session would have ended without them.
    for (int c = 0; c < 8; c++){
        advance_clock(idle_timeout * 2 / 3);
        fixture.service.expire_idle_sessions();
        test_check(fixture.service.status().agent_connected, "An active session ended.");
        client.call_tool("list_programs");
    }

    advance_clock(idle_timeout + std::chrono::seconds(1));
    fixture.service.expire_idle_sessions();
    status = fixture.service.status();
    test_check(!status.agent_connected, "An idle session is still shown as connected.");
    test_check(!status.agent_last_seen.empty(), "The status lost when the agent was last seen.");

    HttpReply reply = client.post({{"jsonrpc", "2.0"}, {"id", 70}, {"method", "tools/list"}});
    test_check(reply.status == 404, "An expired session should get 404, got " + std::to_string(reply.status));

    //  The agent can start a new session.
    McpTestClient again = fixture.make_client();
    again.initialize("idle-test");
    test_check(fixture.service.status().agent_connected, "A new session after expiry isn't shown.");
    again.call_tool("list_programs");
}



//  ---- start_program, stop_program and wait_for_program ----


//  A program status with "changed" from start_program, stop_program or
//  wait_for_program. "note" is set exactly when nothing changed.
void check_changed(const json& result, bool changed, const std::string& note = ""){
    test_check(result["changed"] == changed, "Wrong \"changed\": " + result.dump());
    if (changed && note.empty()){
        test_check(!result.contains("note"), "A note for a change: " + result.dump());
    }else{
        test_check(result.value("note", "").find(note) != std::string::npos, "Expected a note with \"" + note + "\": " + result.dump());
    }
}

//  last_stop: null (reason ""), or how the latest run ended.
void check_last_stop(const json& status, const std::string& reason, const std::string& message){
    test_check(status.contains("last_stop"), "No last_stop: " + status.dump());
    const json& last_stop = status["last_stop"];
    if (reason.empty()){
        test_check(last_stop.is_null(), "last_stop should be null: " + status.dump());
        return;
    }
    test_check(last_stop.is_object() && last_stop["reason"] == reason, "Wrong last_stop reason: " + status.dump());
    test_check(last_stop["message"] == message, "Wrong last_stop message: " + status.dump());
    std::string time = last_stop["time"].get<std::string>();
    test_check(time.size() == 24 && time[10] == 'T' && time.back() == 'Z', "last_stop.time isn't a UTC time: " + time);
}

//  Runs "action" on the pool after "delay", e.g. to change the fake
//  program's state while the caller is in a wait_for_program call.
AsyncTask after_delay(ThreadPool& thread_pool, std::chrono::milliseconds delay, std::function<void()> action){
    return thread_pool.dispatch_now_blocking([delay, action = std::move(action)]{
        std::this_thread::sleep_for(delay);
        action();
    });
}

//  Waits until "condition" is true, for at most 30 s: what the tests wait for
//  happens on the server's threads, which can be slow under load. Returns
//  whether it became true, so a test fails instead of hanging.
bool poll_until(const std::function<bool()>& condition){
    WallClock give_up = current_time() + std::chrono::seconds(30);
    while (!condition()){
        if (current_time() >= give_up){
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

//  Runs "action" on the pool once "reads" (a count of reads of the program's
//  status) goes up, e.g. to change the program's state after a
//  wait_for_program call has read it, however long the call waited in the
//  server's queue. Call it just before the call.
AsyncTask after_status_read(ThreadPool& thread_pool, const std::atomic<size_t>& reads, std::function<void()> action){
    size_t before = reads.load();
    return thread_pool.dispatch_now_blocking([&reads, before, action = std::move(action)]{
        //  Runs it anyway after the give-up time, so the test fails instead
        //  of hanging.
        poll_until([&]{ return reads.load() != before; });
        action();
    });
}

double seconds_since(WallClock start){
    return std::chrono::duration<double>(current_time() - start).count();
}


//  start_program and stop_program act on the open program; starting a running
//  program or stopping a stopped one changes nothing and says so.
void test_start_stop_program(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    call_fails(client, "start_program", json::object(), "no program is open; open one with open_program");
    call_fails(client, "stop_program", json::object(), "no program is open; open one with open_program");
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json started = call_ok(client, "start_program");
    check_status(started, BENCH_SIT, "running", "");
    check_changed(started, true);
    check_last_stop(started, "", "");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "running", "");
    test_check(fixture.logger.contains("[AgentServer] Tool call: start_program {}"), "The start was not logged.");

    json again = call_ok(client, "start_program");
    check_status(again, BENCH_SIT, "running", "");
    check_changed(again, false, "program '" + BENCH_SIT + "' is already running; nothing changed");
    test_check(fixture.backend.start_program_calls == 1, "A running program was started again.");

    json stopped = call_ok(client, "stop_program");
    check_status(stopped, BENCH_SIT, "stopped", "");
    check_changed(stopped, true);
    check_last_stop(stopped, "stopped", "");
    check_last_stop(call_ok(client, "program_status"), "stopped", "");

    json not_running = call_ok(client, "stop_program");
    check_status(not_running, BENCH_SIT, "stopped", "");
    check_changed(not_running, false, "program '" + BENCH_SIT + "' isn't running; nothing changed");
    test_check(fixture.backend.stop_program_calls == 1, "A stopped program was stopped again.");

    //  Starting again clears how the last run ended.
    check_last_stop(call_ok(client, "start_program"), "", "");
    call_fails(client, "start_program", {{"now", true}}, "unknown argument");
}


//  Starting is refused while the program is stopping or loading, and when it
//  can't start (e.g. invalid options), with the program's reason. Stopping a
//  stopping or loading program changes nothing.
void test_start_stop_refused(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    fixture.backend.set_start_error("Invalid game language.");
    call_fails(client, "start_program", json::object(), "program '" + BENCH_SIT + "' didn't start: \"Invalid game language.\". Check its options");
    check_status(call_ok(client, "program_status"), BENCH_SIT, "stopped", "");
    fixture.backend.set_start_error("");

    fixture.backend.set_program_state(ProgramState::STOPPING);
    call_fails(client, "start_program", json::object(), "program '" + BENCH_SIT + "' is stopping; call wait_for_program until it has stopped");
    json stopping = call_ok(client, "stop_program");
    check_status(stopping, BENCH_SIT, "stopping", "");
    check_changed(stopping, false, "is already stopping; wait_for_program returns when it has stopped");

    fixture.backend.set_program_state(ProgramState::NOT_READY);
    call_fails(client, "start_program", json::object(), "program '" + BENCH_SIT + "' is still loading; call wait_for_program");
    check_changed(call_ok(client, "stop_program"), false, "isn't running; nothing changed");

    test_check(fixture.backend.start_program_calls == 1, "The backend was asked to start a stopping or loading program.");
    test_check(fixture.backend.stop_program_calls == 0, "The backend was asked to stop a program that wasn't running.");
}


//  A program that stops by itself during wait_for_program: the wait returns
//  at once with the final state, stats and how it ended, and program_status
//  shows the same.
void test_wait_for_program_change(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    call_ok(client, "start_program");

    WallClock start = current_time();
    AsyncTask shiny = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.set_program_stats("Sits: 40, Shinies: 1");
        fixture.backend.end_program_run(ProgramStopReason::FINISHED, "Found a shiny!");
    });
    json result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
    double waited = seconds_since(start);
    shiny.wait_and_rethrow_exceptions();

    check_status(result, BENCH_SIT, "stopped", "Sits: 40, Shinies: 1");
    check_changed(result, true);
    check_last_stop(result, "finished", "Found a shiny!");
    test_check(result["timeout_s"] == 30 && !result.contains("clamped_from"), "Wrong timeout_s: " + result.dump());
    test_check(waited < 10, "wait_for_program didn't return on the change: " + std::to_string(waited) + " s");
    json status = call_ok(client, "program_status");
    check_status(status, BENCH_SIT, "stopped", "Sits: 40, Shinies: 1");
    check_last_stop(status, "finished", "Found a shiny!");

    //  An error ends the next run.
    call_ok(client, "start_program");
    AsyncTask error = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.end_program_run(ProgramStopReason::PROGRAM_ERROR, "The console is not responding.");
    });
    result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
    error.wait_and_rethrow_exceptions();
    check_status(result, BENCH_SIT, "stopped", "Sits: 40, Shinies: 1");
    check_last_stop(result, "error", "The console is not responding.");

    //  The user starting it from the GUI is a change too.
    AsyncTask user_start = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.set_program_state(ProgramState::RUNNING);
    });
    result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
    user_start.wait_and_rethrow_exceptions();
    check_status(result, BENCH_SIT, "running", "Sits: 40, Shinies: 1");
    check_changed(result, true);
}


//  Without a state change, wait_for_program returns after the timeout and
//  says so. Bad timeouts, and no open program, are refused.
void test_wait_for_program_timeout(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    call_fails(client, "wait_for_program", {{"timeout_s", 1}}, "no program is open; open one with open_program");
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    call_ok(client, "start_program");
    fixture.backend.set_program_stats("Sits: 5");

    WallClock start = current_time();
    json result = call_ok(client, "wait_for_program", {{"timeout_s", 0.5}});
    double waited = seconds_since(start);
    check_status(result, BENCH_SIT, "running", "Sits: 5");
    check_changed(result, false, "the state didn't change within the timeout; call wait_for_program again");
    test_check(result["timeout_s"] == 0.5 && !result.contains("clamped_from"), "Wrong timeout_s: " + result.dump());
    test_check(waited >= 0.45 && waited < 10, "wait_for_program didn't wait for the timeout: " + std::to_string(waited) + " s");

    //  A change before the call doesn't end a later wait.
    fixture.backend.set_program_state(ProgramState::STOPPED);
    check_changed(call_ok(client, "wait_for_program", {{"timeout_s", 0}}), false, "didn't change");

    call_fails(client, "wait_for_program", json::object(), "timeout_s");
    call_fails(client, "wait_for_program", {{"timeout_s", -1}}, "must be >= 0");
    call_fails(client, "wait_for_program", {{"timeout_s", "60"}}, "timeout_s");
}


//  A timeout above the cap is clamped, and the result says so. The tool's
//  description gives the cap.
void test_wait_for_program_clamped(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    call_ok(client, "start_program");

    AsyncTask stop = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.end_program_run(ProgramStopReason::FINISHED, "");
    });
    json result = call_ok(client, "wait_for_program", {{"timeout_s", 100000}});
    stop.wait_and_rethrow_exceptions();
    check_changed(result, true);
    test_check(result["clamped_from"] == 100000, "No clamped_from: " + result.dump());
    double cap = result["timeout_s"].get<double>();
    test_check(cap >= 60 && cap < 300, "The cap isn't a few minutes, under common client timeouts: " + result.dump());

    std::string cap_text = std::to_string((int)cap) + " s";
    for (const AgentToolDefinition& tool : app_tool_definitions().tools()){
        if (tool.name == "wait_for_program"){
            test_check(tool.description.find(cap_text) != std::string::npos, "The description doesn't give the cap, " + cap_text + ".");
        }
    }

    //  At the cap, nothing is clamped.
    call_ok(client, "start_program");
    AsyncTask stop_again = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.end_program_run(ProgramStopReason::FINISHED, "");
    });
    result = call_ok(client, "wait_for_program", {{"timeout_s", cap}});
    stop_again.wait_and_rethrow_exceptions();
    test_check(result["timeout_s"] == cap && !result.contains("clamped_from"), "A timeout at the cap was clamped: " + result.dump());
}


//  Stopping the service ends a wait in flight instead of waiting minutes for
//  it, and a restarted service waits again.
void test_wait_for_program_service_stop(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    call_ok(client, "start_program");

    std::atomic<bool> wait_returned{false};
    AsyncTask wait = thread_pool.dispatch_now_blocking([&]{
        try{
            client.call_tool("wait_for_program", {{"timeout_s", 1000}});
        }catch (const std::exception&){
            //  The connection closes when the service stops.
        }
        wait_returned = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    test_check(!wait_returned, "wait_for_program returned without a change.");

    WallClock start = current_time();
    fixture.service.stop();
    double stopping = seconds_since(start);
    wait.wait_and_rethrow_exceptions();
    test_check(wait_returned, "wait_for_program is still waiting.");
    test_check(stopping < 10, "Stopping the service waited for wait_for_program: " + std::to_string(stopping) + " s");

    start_on_free_port(fixture.service, AgentServiceFixture::default_config());
    McpTestClient again = fixture.make_client();
    again.initialize();
    check_changed(call_ok(again, "wait_for_program", {{"timeout_s", 0.3}}), false, "didn't change");
}


//  The production backend, through the program tracker: start and stop go to
//  the open program and return its errors, and state changes the tracker
//  reports end wait_for_program. Uses the tracker singleton, so it runs in
//  test_production_backend_with_tracker(), not on its own.
void test_start_stop_wait_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());

    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    call_fails(client, "start_program", json::object(), "no program is open");
    call_fails(client, "wait_for_program", {{"timeout_s", 1}}, "no program is open");

    {
        TrackedTestProgram stopped(BENCH_SIT, ProgramState::STOPPED);
        stopped.start_error = "Program is not ready.";
        call_fails(client, "start_program", json::object(), "didn't start: \"Program is not ready.\"");
        stopped.start_error = "";
        check_changed(call_ok(client, "start_program"), true);
        check_changed(call_ok(client, "stop_program"), false, "isn't running");
        test_check(stopped.start_calls == 2 && stopped.stop_calls == 0, "The tracked program wasn't asked as expected.");

        //  The open program's state change, through the tracker, ends a wait.
        AsyncTask change = after_status_read(thread_pool, stopped.status_reads, [&]{
            stopped.set_state(ProgramState::RUNNING);
        });
        WallClock start = current_time();
        json result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
        double waited = seconds_since(start);
        change.wait_and_rethrow_exceptions();
        check_status(result, BENCH_SIT, "running", "Sits: 7");
        check_changed(result, true);
        test_check(waited < 10, "wait_for_program didn't return on the tracker's state change: " + std::to_string(waited) + " s");
    }
    {
        //  Another tracked program's state changes (e.g. the panel being
        //  replaced) don't end a wait on the open one, the newest.
        TrackedTestProgram other(BOX_SORTER, ProgramState::STOPPED);
        TrackedTestProgram open(BENCH_SIT, ProgramState::RUNNING);
        AsyncTask change = after_delay(thread_pool, std::chrono::milliseconds(100), [&]{
            other.set_state(ProgramState::RUNNING);
            other.set_state(ProgramState::STOPPED);
        });
        WallClock start = current_time();
        json result = call_ok(client, "wait_for_program", {{"timeout_s", 0.6}});
        double waited = seconds_since(start);
        change.wait_and_rethrow_exceptions();
        check_status(result, BENCH_SIT, "running", "Sits: 7");
        check_changed(result, false, "didn't change");
        test_check(waited >= 0.55, "Another program's state change ended the wait: " + std::to_string(waited) + " s");

        //  While a stop waits for the program, the tracker's lock is free:
        //  status reads and waits return at once, within their timeout.
        open.hold_stop = true;
        McpTestClient stopper(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
        stopper.initialize();
        AsyncTask stop = thread_pool.dispatch_now_blocking([&]{
            check_changed(call_ok(stopper, "stop_program"), true);
        });
        ScopeExit release_stop([&]{
            open.hold_stop = false;     //  before "stop" is waited for
        });
        test_check(poll_until([&]{ return open.stop_calls == 1; }), "The program wasn't asked to stop.");
        start = current_time();
        check_status(call_ok(client, "program_status"), BENCH_SIT, "running", "Sits: 7");
        check_changed(call_ok(client, "wait_for_program", {{"timeout_s", 0.3}}), false, "didn't change");
        waited = seconds_since(start);
        open.hold_stop = false;
        stop.wait_and_rethrow_exceptions();
        test_check(waited < 5, "A stop in progress held up program_status and wait_for_program: " + std::to_string(waited) + " s");

        check_changed(call_ok(client, "start_program"), false, "already running");
        test_check(open.start_calls == 0 && open.stop_calls == 1, "The tracked program wasn't asked as expected.");
    }
    {
        //  A program still being built, or being destroyed, isn't
        //  controllable: it isn't the open program, and isn't started.
        TrackedTestProgram open(BENCH_SIT, ProgramState::STOPPED);
        TrackedTestProgram building(BOX_SORTER, ProgramState::STOPPED);
        ProgramTracker::instance().set_controllable(building.id(), false);
        check_status(call_ok(client, "program_status"), BENCH_SIT, "stopped", "Sits: 7");
        check_changed(call_ok(client, "start_program"), true);
        test_check(open.start_calls == 1 && building.start_calls == 0, "A program that isn't controllable was started.");
        test_check(
            !ProgramTracker::instance().start_program(building.id()).empty() && building.start_calls == 0,
            "The tracker started a program that isn't controllable."
        );
    }
}

//  ---- get_options and set_options ----
//  The fake programs' options are real options (FakeProgramOptions), so these
//  tests also test apply_option_changes(), which the app uses.

//  The fake programs' options before anything changes them.
json default_fake_options(){
    return {
        {"WALK_DIRECTION", "forward"},
        {"WALK_FORWARD_DURATION", "2000 ms"},
        {"PERIODIC_SAVE", 100},
        {"SOUND_THRESHOLD", 0.9},
        {"DAY_NIGHT_FILTER", {{"Enabled", false}, {"FilterMode", "day"}}},
    };
}

//  get_options' "options", checking that it is about "identifier".
json get_options_of(McpTestClient& client, const std::string& identifier){
    json result = call_ok(client, "get_options");
    test_check(result["identifier"] == identifier, "get_options: wrong program: " + result.dump());
    return result["options"];
}

//  Calls set_options, which must fail, and checks its error has each of `expected`.
void set_options_fails(McpTestClient& client, const json& options, const std::vector<std::string>& expected){
    json result = client.call_tool("set_options", {{"options", options}});
    test_check(result["isError"].get<bool>(), "set_options should have failed: " + result.dump());
    std::string text = result_text(result);
    for (const std::string& part : expected){
        test_check(text.find(part) != std::string::npos, "Expected \"" + part + "\" in: " + text);
    }
}


//  get_options returns the open program's options as they are saved.
void test_get_options(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    call_fails(client, "get_options", json::object(), NO_OPEN_PROGRAM_ERROR);
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json options = get_options_of(client, BENCH_SIT);
    test_check(options == default_fake_options(), "Wrong options: " + options.dump());
    test_check(options == to_nlohmann(fixture.backend.options.to_json()), "get_options isn't the saved form.");
    call_fails(client, "get_options", {{"verbose", true}}, "unknown argument");

    //  They can be read while the program runs.
    fixture.backend.set_program_state(ProgramState::RUNNING);
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "get_options failed while running.");
}


//  get_options' output passed back unchanged changes nothing, and so does
//  an empty change.
void test_set_options_round_trip(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json before = get_options_of(client, BENCH_SIT);
    json result = call_ok(client, "set_options", {{"options", before}});
    test_check(result["identifier"] == BENCH_SIT && result["options"] == before, "Wrong result: " + result.dump());
    test_check(get_options_of(client, BENCH_SIT) == before, "The round trip changed the options.");

    result = call_ok(client, "set_options", {{"options", json::object()}});
    test_check(result["options"] == json::object(), "Wrong result for no changes: " + result.dump());
    test_check(get_options_of(client, BENCH_SIT) == before, "No changes changed the options.");
    test_check(fixture.backend.set_options_calls == 2, "The backend was not asked twice.");

    call_fails(client, "set_options", json::object(), "options");
    call_fails(client, "set_options", {{"options", json::array({1})}}, "options");
    test_check(fixture.backend.set_options_calls == 2, "The backend was asked despite invalid arguments.");
}


//  A partial update changes only the named options; in a group, only the
//  named keys.
void test_set_options_partial(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json result = call_ok(client, "set_options", {{"options", {
        {"PERIODIC_SAVE", 50},
        {"DAY_NIGHT_FILTER", {{"Enabled", true}}},
    }}});
    json changed = {
        {"PERIODIC_SAVE", 50},
        {"DAY_NIGHT_FILTER", {{"Enabled", true}, {"FilterMode", "day"}}},
    };
    test_check(result["options"] == changed, "Wrong result: " + result.dump());
    test_check(fixture.logger.contains("[AgentServer] Tool call: set_options"), "The call was not logged.");

    json expected = default_fake_options();
    expected["PERIODIC_SAVE"] = 50;
    expected["DAY_NIGHT_FILTER"]["Enabled"] = true;
    test_check(get_options_of(client, BENCH_SIT) == expected, "Wrong options after the change.");
    test_check(
        fixture.backend.options.PERIODIC_SAVE == 50 && fixture.backend.options.DAY_NIGHT_FILTER.enabled(),
        "The options themselves didn't change."
    );

    //  A group key on its own keeps the group's other keys. A whole number
    //  is a number.
    call_ok(client, "set_options", {{"options", {
        {"DAY_NIGHT_FILTER", {{"FilterMode", "night"}}},
        {"SOUND_THRESHOLD", 1},
        {"WALK_DIRECTION", "left"},
    }}});
    expected["DAY_NIGHT_FILTER"]["FilterMode"] = "night";
    expected["SOUND_THRESHOLD"] = 1.0;
    expected["WALK_DIRECTION"] = "left";
    test_check(get_options_of(client, BENCH_SIT) == expected, "Wrong options after the second change.");
}


//  Invalid values reject the whole update, with one error per option, and
//  nothing changes.
void test_set_options_invalid(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    set_options_fails(
        client,
        {
            {"PERIODIC_SAVE", 5000},
            {"WALK_DIRECTION", "backward"},
            {"SOUND_THRESHOLD", 5.0},
            {"DAY_NIGHT_FILTER", {{"Enabled", "yes"}, {"FilterMode", "night"}}},
        },
        {
            "set_options changed nothing (4 problems):",
            "\n- option 'PERIODIC_SAVE' can't hold 5000 (it would become 1000): out of range, or not in the form it takes",
            "\n- option 'WALK_DIRECTION' doesn't allow \"backward\" (out of range, or not one of its choices); it is \"forward\"",
            "\n- option 'SOUND_THRESHOLD' can't hold 5.0 (it would become 1.0): out of range, or not in the form it takes",
            "\n- option 'DAY_NIGHT_FILTER.Enabled' takes true or false, not a string",
        }
    );
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "A rejected update changed the options.");
    test_check(fixture.backend.options.DAY_FILTER_MODE.current_value() == 0, "The valid part of a rejected update was kept.");

    //  One problem is one line.
    call_fails(client, "set_options", {{"options", {{"PERIODIC_SAVE", "50"}}}},
        "set_options changed nothing: option 'PERIODIC_SAVE' takes a whole number, not a string"
    );
    call_fails(client, "set_options", {{"options", {{"DAY_NIGHT_FILTER", 1}}}},
        "set_options changed nothing: option 'DAY_NIGHT_FILTER' takes an object, not a whole number"
    );

    //  A value the option takes, but then reports as invalid.
    call_fails(client, "set_options", {{"options", {{"WALK_FORWARD_DURATION", "soon"}, {"PERIODIC_SAVE", 10}}}},
        "set_options changed nothing: with options 'PERIODIC_SAVE', 'WALK_FORWARD_DURATION' changed, the options are invalid: "
    );
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "A rejected update changed the options.");

    //  A per-value error and a validity error in one update: both are
    //  listed, one per bad field, and nothing changes (issue #30).
    set_options_fails(
        client,
        {
            {"WALK_FORWARD_DURATION", "soon"},
            {"PERIODIC_SAVE", -5},
        },
        {
            "set_options changed nothing (2 problems):",
            "option 'PERIODIC_SAVE'",
            "the options are invalid",
            "WALK_FORWARD_DURATION",
        }
    );
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "A rejected update changed the options.");
}


//  Unknown names reject the whole update, each one listed.
void test_set_options_unknown(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    set_options_fails(
        client,
        {
            {"NO_SUCH_OPTION", 1},
            {"DAY_NIGHT_FILTER", {{"NoSuchKey", true}}},
            {"PERIODIC_SAVE", 50},
        },
        {
            "set_options changed nothing (2 problems):",
            "\n- unknown option 'DAY_NIGHT_FILTER.NoSuchKey'",
            "\n- unknown option 'NO_SUCH_OPTION'",
        }
    );
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "An update with unknown names changed the options.");

    //  Names are case-sensitive, as saved.
    call_fails(client, "set_options", {{"options", {{"periodic_save", 50}}}}, "set_options changed nothing: unknown option 'periodic_save'");
}


//  A program's own validity rule across options (ProgramInstance::check_validity())
//  rejects the whole update.
void test_set_options_program_validity(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    //  Each change on its own is fine; together they break the rule.
    call_ok(client, "set_options", {{"options", {{"WALK_FORWARD_DURATION", "0 ms"}}}});
    json before = get_options_of(client, BENCH_SIT);
    call_fails(
        client, "set_options", {{"options", {{"DAY_NIGHT_FILTER", {{"Enabled", true}}}, {"PERIODIC_SAVE", 50}}}},
        "set_options changed nothing: with options 'DAY_NIGHT_FILTER.Enabled', 'PERIODIC_SAVE' changed, the options are invalid: "
        "Run Forward Only During Day/Night needs a Run Forward Duration."
    );
    test_check(get_options_of(client, BENCH_SIT) == before, "A change the program's rule rejects changed the options.");
    test_check(!fixture.backend.options.DAY_NIGHT_FILTER.enabled(), "The group was left enabled.");
}


//  Options can't be changed while the program runs or stops, or when no
//  program is open.
void test_set_options_refused(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    json change = {{"options", {{"PERIODIC_SAVE", 50}}}};

    call_fails(client, "set_options", change, NO_OPEN_PROGRAM_ERROR);

    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    fixture.backend.set_program_state(ProgramState::RUNNING);
    call_fails(client, "set_options", change, "program '" + BENCH_SIT + "' is running; stop it first");
    fixture.backend.set_program_state(ProgramState::STOPPING);
    call_fails(client, "set_options", change, "program '" + BENCH_SIT + "' is stopping; wait until it has stopped");
    test_check(get_options_of(client, BENCH_SIT) == default_fake_options(), "The options changed while the program ran.");

    //  A program that isn't ready yet can be set up.
    fixture.backend.set_program_state(ProgramState::NOT_READY);
    call_ok(client, "set_options", change);
    fixture.backend.set_program_state(ProgramState::STOPPED);
    call_ok(client, "set_options", {{"options", {{"PERIODIC_SAVE", 60}}}});
    test_check(fixture.backend.options.PERIODIC_SAVE == 60, "The options didn't change once stopped.");
}


//  The production backend, through the program tracker, without a main
//  window (as in these tests): reading and changing options is refused
//  clearly, as they are read and changed on the GUI thread. Uses the
//  tracker singleton: see test_production_backend_with_tracker().
void test_options_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());

    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    json change = {{"options", {{"PERIODIC_SAVE", 50}}}};
    TrackedTestProgram open(BENCH_SIT, ProgramState::STOPPED);
    call_fails(client, "get_options", json::object(), "options can't be read now: the program list isn't shown");
    call_fails(client, "set_options", change, "options can't be changed now: the program list isn't shown");
}


//  ---- list_locations and the Fast Travel To program ----

//  How many Legends Z-A travel spots PA's location database has.
const size_t TRAVEL_SPOT_COUNT = 67;

//  list_locations' "locations", checking its shape: exactly
//  {"locations": [{"slug", "display_name"}, ...]}, with no duplicates.
json list_locations_of(McpTestClient& client){
    json result = call_ok(client, "list_locations");
    test_check(result.is_object() && result.size() == 1 && result.contains("locations"), "list_locations: wrong shape: " + result.dump());
    const json& locations = result["locations"];
    test_check(locations.is_array(), "list_locations: \"locations\" isn't an array: " + result.dump());
    std::set<std::string> slugs;
    std::set<std::string> names;
    for (const json& location : locations){
        test_check(
            location.is_object() && location.size() == 2 &&
            location.contains("slug") && location["slug"].is_string() &&
            location.contains("display_name") && location["display_name"].is_string(),
            "list_locations: a location isn't {\"slug\", \"display_name\"}: " + location.dump()
        );
        std::string slug = location["slug"].get<std::string>();
        std::string name = location["display_name"].get<std::string>();
        test_check(!slug.empty() && !name.empty(), "list_locations: an empty slug or name: " + location.dump());
        test_check(slugs.insert(slug).second, "list_locations: duplicate slug: " + slug);
        test_check(names.insert(name).second, "list_locations: duplicate display name: " + name);
    }
    return locations;
}

//  The display name of "slug" in list_locations' "locations", or "".
std::string display_name_of(const json& locations, const std::string& slug){
    for (const json& location : locations){
        if (location["slug"] == slug){
            return location["display_name"].get<std::string>();
        }
    }
    return "";
}


//  list_locations returns every travel spot once, in the fast travel menu's
//  order, with English names: without the hyperspace entry point, and with
//  one wild-zone-20 (PA's database has it twice), as the research bridge's
//  test fixture (AgentIntegrations/ResearchBridge/tests/fixtures/locations.json)
//  has them. agent_mcp_client_check.py compares the slugs with that fixture.
void test_list_locations(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    json locations = list_locations_of(client);
    test_check(
        locations.size() == TRAVEL_SPOT_COUNT,
        "Expected " + std::to_string(TRAVEL_SPOT_COUNT) + " travel spots: " + locations.dump()
    );
    test_check(
        locations.front()["slug"] == "centrico-plaza" && locations.back()["slug"] == "battle-zone-3",
        "Not in the menu's order: " + locations.dump()
    );
    test_check(display_name_of(locations, "hyperspace-entry-point").empty(), "The hyperspace entry point is listed.");
    const std::vector<std::pair<std::string, std::string>> names{
        {"vert-pokemon-center", "Vert Pok\xc3\xa9mon Center"},
        {"gare-de-lumiose", "Gare de Lumiose"},
        {"cafe-action", "Caf\xc3\xa9 Action!"},
        {"wild-zone-20", "Wild Zone 20"},
        {"lumiose-sewers-1", "Lumiose Sewers 1"},
        {"lumiose-sewers-2", "Lumiose Sewers 2"},
        {"battle-zone-1", "Battle Zone 1"},
        {"battle-zone-3", "Battle Zone 3"},
    };
    for (const auto& item : names){
        test_check(
            display_name_of(locations, item.first) == item.second,
            item.first + " should be \"" + item.second + "\": " + locations.dump()
        );
    }
    call_fails(client, "list_locations", {{"verbose", true}}, "unknown argument");
}


//  An agent's whole trip: list_locations, open the Fast Travel To program,
//  set its destination to one of the slugs, start it and wait for it to
//  finish.
void test_fast_travel_trip(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    json locations = list_locations_of(client);
    const std::string slug = "vert-pokemon-center";
    const std::string name = display_name_of(locations, slug);
    test_check(!name.empty(), slug + " is not listed.");

    check_status(
        call_ok(client, "open_program", {{"identifier", FAKE_FAST_TRAVEL_TO}}),
        FAKE_FAST_TRAVEL_TO, "stopped", ""
    );
    test_check(
        get_options_of(client, FAKE_FAST_TRAVEL_TO) == json{{"DESTINATION", "centrico-plaza"}},
        "Wrong default options."
    );
    json changed = call_ok(client, "set_options", {{"options", {{"DESTINATION", slug}}}});
    test_check(changed["options"] == json{{"DESTINATION", slug}}, "set_options: wrong result: " + changed.dump());
    test_check(
        to_nlohmann(fixture.backend.fast_travel_options.to_json())["DESTINATION"] == slug,
        "The destination option doesn't hold " + slug + "."
    );

    json started = call_ok(client, "start_program");
    check_status(started, FAKE_FAST_TRAVEL_TO, "running", "");
    check_changed(started, true);

    //  What the program does when it arrives.
    const std::string arrived = NintendoSwitch::PokemonLZA::fast_travel_arrived_message(name);
    AsyncTask flight = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        fixture.backend.set_program_stats("Arrived: 1, Not Found: 0, Pursued: 0");
        fixture.backend.end_program_run(ProgramStopReason::FINISHED, arrived);
    });
    json result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
    flight.wait_and_rethrow_exceptions();
    check_status(result, FAKE_FAST_TRAVEL_TO, "stopped", "Arrived: 1, Not Found: 0, Pursued: 0");
    check_changed(result, true);
    check_last_stop(result, "finished", arrived);
}


//  The destination takes only list_locations' slugs: anything else is
//  rejected and changes nothing.
void test_fast_travel_unknown_destination(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", FAKE_FAST_TRAVEL_TO}});
    call_ok(client, "set_options", {{"options", {{"DESTINATION", "hotel-z"}}}});

    const json before = get_options_of(client, FAKE_FAST_TRAVEL_TO);
    //  A display name is not a slug, though the option loads saved display
    //  names for backward compatibility.
    for (const char* destination : {"no-such-spot", "hyperspace-entry-point", "Hotel Z", ""}){
        set_options_fails(
            client, {{"DESTINATION", destination}},
            {"option 'DESTINATION'", "not one of its choices", "it is \"hotel-z\""}
        );
    }
    set_options_fails(client, {{"DESTINATION", 3}}, {"option 'DESTINATION' takes a string"});
    test_check(get_options_of(client, FAKE_FAST_TRAVEL_TO) == before, "A rejected destination changed the options.");
    test_check(
        to_nlohmann(fixture.backend.fast_travel_options.to_json())["DESTINATION"] == "hotel-z",
        "A rejected destination changed the option."
    );
}


//  A trip that fails: the program ends with an error (with the real
//  program's messages) when the travel spot isn't in the fast travel list,
//  and when wild Pokemon are pursuing the player.
void test_fast_travel_errors(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    const std::string name = display_name_of(list_locations_of(client), "wild-zone-7");
    test_check(!name.empty(), "wild-zone-7 is not listed.");
    call_ok(client, "open_program", {{"identifier", FAKE_FAST_TRAVEL_TO}});
    call_ok(client, "set_options", {{"options", {{"DESTINATION", "wild-zone-7"}}}});

    const std::vector<std::pair<std::string, std::string>> runs{
        {"Arrived: 0, Not Found: 1, Pursued: 0", NintendoSwitch::PokemonLZA::fast_travel_not_found_message(name)},
        {"Arrived: 0, Not Found: 1, Pursued: 1", NintendoSwitch::PokemonLZA::fast_travel_pursued_message(name)},
    };
    for (const auto& run : runs){
        check_changed(call_ok(client, "start_program"), true);
        AsyncTask failure = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
            fixture.backend.set_program_stats(run.first);
            fixture.backend.end_program_run(ProgramStopReason::PROGRAM_ERROR, run.second);
        });
        json result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
        failure.wait_and_rethrow_exceptions();
        check_status(result, FAKE_FAST_TRAVEL_TO, "stopped", run.first);
        check_changed(result, true);
        check_last_stop(result, "error", run.second);
    }
}


//  The real Fast Travel To program has the fake one's destination option:
//  its choices are list_locations' slugs, and nothing else. It refuses the
//  Battle Zones, which it can't tell apart.
void test_fast_travel_program_options(Logger&, ThreadPool&){
    NintendoSwitch::PokemonLZA::FastTravelTo program;
    json options = to_nlohmann(program.to_json());
    test_check(options["DESTINATION"] == "centrico-plaza", "Wrong default destination: " + options.dump());
    test_check(options["LANGUAGE"].is_string(), "The program has no LANGUAGE option: " + options.dump());

    std::vector<NintendoSwitch::PokemonLZA::TravelSpotName> locations = NintendoSwitch::PokemonLZA::travel_spot_names();
    test_check(locations.size() == TRAVEL_SPOT_COUNT, "Wrong number of travel spots: " + std::to_string(locations.size()));
    for (const NintendoSwitch::PokemonLZA::TravelSpotName& location : locations){
        JsonValue change = from_nlohmann(json{{"DESTINATION", location.slug}});
        std::vector<std::string> errors = apply_option_changes(program.options(), *change.to_object(), [&]{
            return program.check_validity();
        });
        if (location.slug.starts_with("battle-zone-")){
            test_check(
                errors.size() == 1 && errors[0].find("can't fly to the Battle Zones") != std::string::npos,
                "The destination should refuse " + location.slug + ": " + json(errors).dump()
            );
            continue;
        }
        test_check(errors.empty(), "The destination doesn't take " + location.slug + ": " + json(errors).dump());
        test_check(
            to_nlohmann(program.to_json())["DESTINATION"] == location.slug,
            "The destination isn't " + location.slug + "."
        );
    }
    JsonValue unknown = from_nlohmann(json{{"DESTINATION", "hyperspace-entry-point"}});
    test_check(
        apply_option_changes(program.options(), *unknown.to_object(), nullptr).size() == 1,
        "The destination took the hyperspace entry point."
    );
}


//  The production backend: Fast Travel To is in the Legends Z-A program
//  list, and list_locations has every travel spot. Its ProgramBackend
//  listens to the tracker singleton: see test_production_backend_with_tracker().
void test_fast_travel_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());

    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    json programs = call_ok(client, "list_programs")["programs"];
    auto program = std::find_if(programs.begin(), programs.end(), [](const json& item){
        return item["identifier"] == FAKE_FAST_TRAVEL_TO;
    });
    test_check(program != programs.end(), FAKE_FAST_TRAVEL_TO + " is not listed.");
    test_check(
        (*program)["display_name"] == "Fast Travel To" &&
        (*program)["category"] == "Pok\xc3\xa9mon LZA" &&
        (*program)["section"] == "General",
        "Fast Travel To is listed wrong: " + program->dump()
    );

    json locations = list_locations_of(client);
    test_check(locations.size() == TRAVEL_SPOT_COUNT, "Wrong number of travel spots: " + locations.dump());
}


//  ---- The console tools: screenshots, OCR, direct inputs and logs ----


//  The image block that follows a result's text block: a PNG.
void check_png_image(const json& result){
    test_check(result["content"].size() == 2, "Expected a text block and an image block: " + result.dump().substr(0, 500));
    const json& image = result["content"][1];
    test_check(image["type"] == "image" && image["mimeType"] == "image/png", "Not a PNG image block: " + image.dump().substr(0, 300));
    //  "\x89PNG\r\n\x1a\n" in base64.
    test_check(image["data"].get<std::string>().starts_with("iVBORw0KGgo"), "The image data isn't a base64 PNG.");
}

void check_screenshot_size(const json& fields, size_t width, size_t height){
    const json& screenshot = fields["screenshot"];
    test_check(screenshot["width"] == width && screenshot["height"] == height, "Wrong screenshot size: " + fields.dump());
    test_check(
        screenshot["frame_width"] == FakeAgentBackend::FAKE_FRAME_WIDTH && screenshot["frame_height"] == FakeAgentBackend::FAKE_FRAME_HEIGHT,
        "Wrong frame size: " + fields.dump()
    );
}

//  Calls a tool that must succeed and return a screenshot; returns its structuredContent.
json call_ok_with_image(McpTestClient& client, const std::string& tool, const json& arguments){
    json result = client.call_tool(tool, arguments);
    test_check(!result["isError"].get<bool>(), tool + " failed: " + result_text(result));
    check_png_image(result);
    test_check(json::parse(result_text(result)) == result["structuredContent"], tool + ": the text content doesn't match structuredContent.");
    return result["structuredContent"];
}

std::string tool_description(const std::string& name){
    for (const AgentToolDefinition& tool : app_tool_definitions().tools()){
        if (tool.name == name){
            return tool.description;
        }
    }
    return "";
}


//  AgentInputTestCases.json, PR #1519's cases for the input vocabulary.
void test_input_step_cases(Logger&, ThreadPool&){
    json cases = json::parse(agent_input_test_cases_json_text());
    auto check_error = [](const json& item, const std::function<void()>& parse){
        try{
            parse();
        }catch (const InputError& e){
            test_check(std::string(e.what()).find(item["error"].get<std::string>()) != std::string::npos, "Wrong error for " + item.dump() + ": " + e.what());
            return;
        }
        test_check(false, "No error for " + item.dump());
    };
    for (const json& item : cases["buttons"]){
        if (item.contains("error")){
            check_error(item, [&]{ parse_buttons(item["input"]); });
            continue;
        }
        ParsedButtons buttons = parse_buttons(item["input"]);
        test_check(
            (uint64_t)buttons.buttons == item["bitfield"].get<uint64_t>() && (uint64_t)buttons.dpad == item["dpad"].get<uint64_t>(),
            "Wrong buttons for " + item.dump()
        );
    }
    for (const json& item : cases["sticks"]){
        if (item.contains("error")){
            check_error(item, [&]{ parse_stick(item["input"]); });
            continue;
        }
        JoystickPosition stick = parse_stick(item["input"]);
        test_check(
            std::abs(stick.x - item["x"].get<double>()) < 1e-9 && std::abs(stick.y - item["y"].get<double>()) < 1e-9,
            "Wrong stick position for " + item.dump()
        );
    }
    for (const json& item : cases["steps"]){
        if (item.contains("error")){
            check_error(item, [&]{ parse_step(item["input"]); });
            continue;
        }
        test_check(parse_step(item["input"]).duration_ms() == item["duration_ms"].get<uint64_t>(), "Wrong duration for " + item.dump());
    }
}


//  screenshot returns a PNG image of the open program's console, cropped
//  and scaled as asked; it works while a program runs.
void test_screenshot(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_fails(client, "screenshot", json::object(), "no program is open");
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    check_screenshot_size(call_ok_with_image(client, "screenshot", json::object()), 400, 200);
    json cropped = call_ok_with_image(client, "screenshot", {{"box", {0.25, 0.5, 0.5, 0.25}}});
    check_screenshot_size(cropped, 200, 50);
    test_check(cropped["screenshot"]["box"] == json({0.25, 0.5, 0.5, 0.25}), "The box isn't returned: " + cropped.dump());
    check_screenshot_size(call_ok_with_image(client, "screenshot", {{"max_width", 100}}), 100, 50);

    call_fails(client, "screenshot", {{"box", {0.75, 0, 0.5, 0.5}}}, "isn't inside the screen");
    call_fails(client, "screenshot", {{"box", {0.5, 0.5}}}, "box");

    fixture.backend.set_program_state(ProgramState::RUNNING);
    check_screenshot_size(call_ok_with_image(client, "screenshot", json::object()), 400, 200);

    fixture.backend.set_frame(nullptr);
    call_fails(client, "screenshot", json::object(), "there is no video; ask the user to select the capture card");
}


//  read_text reads the region given by "box" with the backend's OCR.
void test_read_text(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    fixture.backend.set_text("  Sit on the bench?\n");

    json result = call_ok(client, "read_text", {{"box", {0.25, 0.5, 0.5, 0.25}}, {"mode", "line"}, {"language", "jpn"}});
    test_check(result["text"] == "Sit on the bench?", "Wrong text: " + result.dump());
    test_check(result["width"] == 200 && result["height"] == 50 && result["mode"] == "line", "Wrong region or mode: " + result.dump());
    std::vector<FakeAgentBackend::FakeTextRead> reads = fixture.backend.text_reads();
    test_check(reads.size() == 1, "The OCR wasn't asked once.");
    test_check(reads[0].width == 200 && reads[0].height == 50, "The OCR didn't get the region.");
    test_check(reads[0].language == Language::Japanese && reads[0].layout == TextLayout::LINE, "The OCR got the wrong language or layout.");

    //  Defaults: the whole screen, English, a block of text.
    fixture.backend.set_text("");
    result = call_ok(client, "read_text", json::object());
    test_check(result["text"] == "" && result["box"].is_null() && result["width"] == 400, "Wrong result: " + result.dump());
    reads = fixture.backend.text_reads();
    test_check(reads.back().language == Language::English && reads.back().layout == TextLayout::BLOCK, "Wrong defaults.");

    call_fails(client, "read_text", {{"language", "klingon"}}, "language");
    call_fails(client, "read_text", {{"mode", "sparse"}}, "mode");
}


//  wait_and_observe waits, then returns a screenshot.
void test_wait_and_observe(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    WallClock start = current_time();
    json result = call_ok_with_image(client, "wait_and_observe", {{"duration_ms", 300}, {"box", {0, 0, 0.5, 0.5}}});
    double waited = seconds_since(start);
    test_check(waited >= 0.29 && waited < 10, "wait_and_observe didn't wait: " + std::to_string(waited) + " s");
    test_check(result["waited_ms"] == 300, "No waited_ms: " + result.dump());
    check_screenshot_size(result, 200, 100);
    test_check(fixture.backend.presses().empty(), "wait_and_observe pressed something.");
}


//  switch_status shows the console and whether inputs would be sent.
void test_switch_status(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_fails(client, "switch_status", json::object(), "no program is open");
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json status = call_ok(client, "switch_status");
    test_check(status["program"] == BENCH_SIT && status["state"] == "stopped", "Wrong program: " + status.dump());
    test_check(status["inputs_allowed"] == true && status["inputs_refused_because"].is_null(), "Inputs should be allowed: " + status.dump());
    test_check(status["agent_inputs_running"] == false, "No inputs are running: " + status.dump());
    test_check(status["controller"]["ready"] == true && status["controller"]["name"] == "Fake Controller", "Wrong controller: " + status.dump());
    test_check(status["video"]["available"] == true && status["video"]["width"] == 400, "Wrong video: " + status.dump());
    test_check(status["limits"]["max_input_ms"] == MAX_INPUT_MS, "Wrong limits: " + status.dump());

    fixture.backend.set_program_state(ProgramState::RUNNING);
    fixture.backend.set_frame(nullptr);
    status = call_ok(client, "switch_status");
    test_check(status["inputs_allowed"] == false, "Inputs should be refused while running: " + status.dump());
    test_check(status["inputs_refused_because"].get<std::string>().find("is running") != std::string::npos, "No reason: " + status.dump());
    test_check(status["video"]["available"] == false && status["video"]["error"].get<std::string>().find("no video") != std::string::npos, "Wrong video: " + status.dump());
}


//  get_logs returns the last lines of the log, at most "count".
void test_get_logs(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    fixture.backend.set_log_lines({"one", "two", "three", "four"});

    json result = call_ok(client, "get_logs", {{"count", 3}});
    test_check(result["lines"] == json({"two", "three", "four"}) && result["count"] == 3, "Wrong lines: " + result.dump());
    test_check(call_ok(client, "get_logs")["count"] == 4, "The default count isn't 30.");
    call_fails(client, "get_logs", {{"count", 501}}, "count");
}


//  press_buttons, move_stick and run_inputs send their presses to the open
//  program's console at the times the steps give, then return a screenshot
//  (unless observe is false).
void test_direct_inputs(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_fails(client, "press_buttons", {{"buttons", "A"}}, "no program is open");
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json pressed = call_ok_with_image(client, "press_buttons", {{"buttons", "A"}, {"hold_ms", 100}, {"release_ms", 100}, {"repeat", 3}, {"settle_ms", 0}});
    test_check(pressed["presses"] == 3 && pressed["input_ms"] == 600 && pressed["done"] == "press A x3", "Wrong result: " + pressed.dump());
    std::vector<FakeAgentBackend::FakePress> presses = fixture.backend.presses();
    test_check(presses.size() == 3, "Expected 3 presses, got " + std::to_string(presses.size()));
    for (size_t c = 0; c < presses.size(); c++){
        test_check(presses[c].step.pressed.buttons == NintendoSwitch::BUTTON_A && presses[c].step.hold_ms == 100, "Wrong press.");
        if (c > 0){
            double gap = std::chrono::duration<double>(presses[c].time - presses[c - 1].time).count();
            test_check(gap >= 0.18, "The presses aren't 200 ms apart: " + std::to_string(gap) + " s");
        }
    }
    test_check(fixture.logger.contains("[AgentServer] Tool call: press_buttons"), "The inputs weren't logged.");

    json moved = call_ok(client, "move_stick", {{"direction", "up"}, {"duration_ms", 200}, {"buttons", "B"}, {"observe", false}});
    test_check(moved["presses"] == 1 && !moved.contains("screenshot"), "Wrong result: " + moved.dump());
    presses = fixture.backend.presses();
    const InputStep& walk = presses.back().step;
    test_check(
        walk.left_stick && walk.left_stick->y == 1.0 && walk.pressed.buttons == NintendoSwitch::BUTTON_B && walk.hold_ms == 200,
        "move_stick sent the wrong press."
    );

    json ran = call_ok_with_image(client, "run_inputs", {
        {"steps", {{{"buttons", "DOWN"}, {"repeat", 2}}, {{"wait_ms", 100}}, {{"buttons", "A"}}}},
        {"settle_ms", 0},
    });
    test_check(ran["presses"] == 3 && ran["input_ms"] == 580, "Wrong result: " + ran.dump());
    presses = fixture.backend.presses();
    test_check(presses.size() == 7 && presses[4].step.pressed.dpad == NintendoSwitch::DPAD_DOWN, "run_inputs sent the wrong presses.");

    call_fails(client, "press_buttons", {{"buttons", "Q"}}, "Unknown button \"Q\"");
    call_fails(client, "run_inputs", {{"steps", {{{"buttons", "A"}}, {{"buttons", "up+down"}}}}}, "steps[1]: Contradictory");
    call_fails(client, "move_stick", {{"direction", "sideways"}}, "Unknown stick direction");
    test_check(fixture.backend.presses().size() == 7, "Bad inputs sent presses.");
}


//  Direct inputs are refused while the open program runs or stops, with
//  the reason; once it has stopped (or while it loads), they are sent.
void test_direct_inputs_refused_while_running(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    json press = {{"buttons", "A"}, {"observe", false}};

    fixture.backend.set_program_state(ProgramState::RUNNING);
    call_fails(client, "press_buttons", press, "program '" + BENCH_SIT + "' is running, so direct inputs are refused: the program is using the controller");
    call_fails(client, "move_stick", {{"direction", "up"}}, "is running, so direct inputs are refused");
    call_fails(client, "run_inputs", {{"steps", {{{"buttons", "A"}}}}}, "stop it (stop_program), then send them again");
    fixture.backend.set_program_state(ProgramState::STOPPING);
    call_fails(client, "press_buttons", press, "program '" + BENCH_SIT + "' is stopping, so direct inputs are refused");
    test_check(fixture.backend.presses().empty(), "Inputs were sent while the program ran.");

    fixture.backend.set_program_state(ProgramState::STOPPED);
    call_ok(client, "press_buttons", press);
    fixture.backend.set_program_state(ProgramState::NOT_READY);
    call_ok(client, "press_buttons", press);
    test_check(fixture.backend.presses().size() == 2, "Inputs weren't sent while the program was stopped.");
}


//  A sequence over the per-call cap is refused before anything is sent; the
//  descriptions give the cap.
void test_direct_input_cap(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    const std::string cap = std::to_string(MAX_INPUT_MS) + " ms";
    call_fails(client, "run_inputs", {{"steps", {{{"buttons", "A"}}, {{"wait_ms", MAX_INPUT_MS}}}}}, "these inputs last " + std::to_string(MAX_INPUT_MS + 160) + " ms, over the limit of " + cap + " per call, so nothing was sent");
    call_fails(client, "press_buttons", {{"buttons", "A"}, {"hold_ms", 1000}, {"release_ms", 0}, {"repeat", 31}}, "over the limit of " + cap);

    //  No duration may be over the cap: the schema says so, and parse_step()
    //  checks it before any arithmetic (AgentInputTestCases.json), so huge
    //  values can't wrap around the sum.
    const std::string max = "must be <= " + std::to_string(MAX_INPUT_MS);
    const uint64_t huge = (uint64_t)1 << 62;
    call_fails(client, "run_inputs", {{"steps", {{{"buttons", "A"}, {"hold_ms", huge}, {"release_ms", huge}, {"repeat", 2}}}}}, "steps[0].hold_ms " + max);
    call_fails(client, "run_inputs", {{"steps", {{{"wait_ms", 1e30}}}}}, "steps[0].wait_ms " + max);
    call_fails(client, "press_buttons", {{"buttons", "A"}, {"release_ms", MAX_INPUT_MS + 1}}, "release_ms " + max);
    call_fails(client, "move_stick", {{"direction", "up"}, {"duration_ms", huge}}, "duration_ms " + max);
    call_fails(client, "run_inputs", {{"steps", {{{"buttons", "A"}, {"hold_ms", 2.5}}}}}, "steps[0].hold_ms must be an integer");
    test_check(fixture.backend.presses().empty(), "Inputs over the cap were sent.");

    for (const char* tool : {"press_buttons", "move_stick", "run_inputs"}){
        test_check(tool_description(tool).find(cap) != std::string::npos, std::string(tool) + "'s description doesn't give the cap, " + cap + ".");
    }
}


//  Sends a long run_inputs on the pool: 20 presses, 500 ms apart.
AsyncTask send_long_inputs(ThreadPool& thread_pool, McpTestClient& client, json& result){
    return thread_pool.dispatch_now_blocking([&]{
        result = client.call_tool("run_inputs", {
            {"steps", {{{"buttons", "A"}, {"hold_ms", 200}, {"release_ms", 300}, {"repeat", 20}}}},
            {"observe", false},
        });
    });
}

//  Waits until the fake has seen "count" presses.
void wait_for_presses(const FakeAgentBackend& backend, size_t count){
    test_check(poll_until([&]{ return backend.presses().size() >= count; }), "The inputs didn't begin.");
}


//  cancel_all_commands_blocking ends the input call in flight at once and
//  releases the controller; without one, it only releases it; while a
//  program runs, it leaves the controller alone.
void test_cancel_direct_inputs(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    McpTestClient canceller = fixture.make_client();
    client.initialize();
    canceller.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json inputs;
    AsyncTask task = send_long_inputs(thread_pool, client, inputs);
    wait_for_presses(fixture.backend, 1);
    test_check(call_ok(canceller, "switch_status")["agent_inputs_running"] == true, "switch_status doesn't show the inputs.");

    WallClock start = current_time();
    json cancelled = call_ok(canceller, "cancel_all_commands_blocking");
    double cancelling = seconds_since(start);
    WallClock cancelled_at = current_time();
    task.wait_and_rethrow_exceptions();
    double ended = seconds_since(start);
    test_check(cancelled["cancelled_agent_inputs"] == true && cancelled["controller_released"] == true, "Wrong result: " + cancelled.dump());
    test_check(cancelling < 2 && ended < 2, "The cancel wasn't immediate: " + std::to_string(cancelling) + " s, inputs ended after " + std::to_string(ended) + " s");
    test_check(inputs["isError"] == true, "The cancelled inputs didn't fail: " + inputs.dump());
    test_check(result_text(inputs).find("(the rest were not sent), because cancel_all_commands_blocking was called") != std::string::npos, "Wrong error: " + result_text(inputs));
    std::vector<FakeAgentBackend::FakePress> presses = fixture.backend.presses();
    test_check(presses.size() < 5, "Too many presses were sent: " + std::to_string(presses.size()));
    test_check(presses.back().time <= cancelled_at, "A press was sent after the cancel returned.");
    test_check(fixture.backend.release_controller_calls == 1, "The controller wasn't released once.");
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    test_check(fixture.backend.presses().size() == presses.size(), "Presses were sent after the cancel.");

    //  Nothing in flight: it only releases the controller.
    cancelled = call_ok(canceller, "cancel_all_commands_blocking");
    test_check(cancelled["cancelled_agent_inputs"] == false && cancelled["controller_released"] == true, "Wrong result: " + cancelled.dump());
    test_check(fixture.backend.release_controller_calls == 2, "The controller wasn't released.");
    call_ok(client, "press_buttons", {{"buttons", "A"}, {"observe", false}});

    //  A running program's inputs are left alone.
    fixture.backend.set_program_state(ProgramState::RUNNING);
    cancelled = call_ok(canceller, "cancel_all_commands_blocking");
    test_check(cancelled["controller_released"] == false, "A running program's controller was released: " + cancelled.dump());
    test_check(cancelled["note"].get<std::string>().find("its own inputs were left alone") != std::string::npos, "Wrong note: " + cancelled.dump());
    test_check(fixture.backend.release_controller_calls == 2, "A running program's controller was released.");
}


//  The agent can't start a program while its inputs are being sent, and a
//  program that starts anyway (from the GUI) stops the inputs at once.
//  Only one input call runs at a time.
void test_direct_inputs_and_program_start(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    McpTestClient other = fixture.make_client();
    client.initialize();
    other.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json inputs;
    AsyncTask task = send_long_inputs(thread_pool, client, inputs);
    wait_for_presses(fixture.backend, 1);
    call_fails(other, "start_program", json::object(), "your direct inputs (press_buttons, move_stick or run_inputs) are still being sent");
    test_check(fixture.backend.start_program_calls == 0, "The program was asked to start during the inputs.");
    call_fails(other, "press_buttons", {{"buttons", "B"}}, "another direct-input call is still running");

    //  The user starts the program from the GUI.
    WallClock start = current_time();
    fixture.backend.set_program_state(ProgramState::RUNNING);
    WallClock started_at = current_time();
    task.wait_and_rethrow_exceptions();
    test_check(seconds_since(start) < 2, "The inputs didn't stop when the program started.");
    test_check(result_text(inputs).find("program '" + BENCH_SIT + "' started, so the program has the controller") != std::string::npos, "Wrong error: " + result_text(inputs));
    test_check(fixture.backend.presses().back().time <= started_at, "A press was sent after the program started.");
    test_check(fixture.backend.release_controller_calls == 0, "The running program's controller was released.");

    //  Once the inputs are done, the agent can start the program.
    fixture.backend.set_program_state(ProgramState::STOPPED);
    check_changed(call_ok(other, "start_program"), true);
}


//  Stopping the service ends an input call at once.
void test_direct_inputs_service_stop(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    AsyncTask task = thread_pool.dispatch_now_blocking([&]{
        try{
            client.call_tool("run_inputs", {{"steps", {{{"buttons", "A"}, {"hold_ms", 200}, {"release_ms", 300}, {"repeat", 20}}}}});
        }catch (const std::exception&){
            //  The connection closes when the service stops.
        }
    });
    wait_for_presses(fixture.backend, 1);
    WallClock start = current_time();
    fixture.service.stop();
    double stopping = seconds_since(start);
    task.wait_and_rethrow_exceptions();
    test_check(stopping < 5, "Stopping the service waited for the inputs: " + std::to_string(stopping) + " s");
    test_check(fixture.backend.presses().size() < 5, "The inputs went on.");
    test_check(fixture.backend.release_controller_calls == 1, "The controller wasn't released.");
}


//  A program that starts (from the GUI or Discord) while the agent holds a
//  long press ends the call at once; nothing more is queued, and the
//  controller is left to the program, whose run begins by cancelling what
//  was queued (ConsoleProgramSession::internal_run_program()).
void test_direct_inputs_program_start_mid_hold(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json inputs;
    AsyncTask task = thread_pool.dispatch_now_blocking([&]{
        inputs = client.call_tool("move_stick", {{"direction", "up"}, {"duration_ms", 20000}, {"observe", false}});
    });
    wait_for_presses(fixture.backend, 1);
    WallClock start = current_time();
    fixture.backend.set_program_state(ProgramState::RUNNING);
    task.wait_and_rethrow_exceptions();
    test_check(seconds_since(start) < 2, "The hold didn't end when the program started.");
    test_check(result_text(inputs).find("program '" + BENCH_SIT + "' started, so the program has the controller") != std::string::npos, "Wrong error: " + result_text(inputs));
    test_check(fixture.backend.presses().size() == 1 && fixture.backend.release_controller_calls == 0, "The program's controller was touched.");
}

//  An input source tells its observers (the agent API's takeover watch)
//  about every input, but observers don't count as listeners, so they don't
//  enable inputs: the gamepad's release gate (GamepadInputGate) only arms
//  while a controller listens.
class TestInputSource : public ControllerInputSource{
public:
    virtual void stop() noexcept override{}
    virtual void clear_state() override{
        KeyboardInputState released;
        report_input(released);
    }
    void send(ControllerInputState& state){
        report_input(state);
    }
};


//  The user's keyboard or gamepad input ends the agent's input call at once,
//  without touching the controller, and refuses its inputs until the user
//  has left the controls alone for USER_CONTROL_TIMEOUT.
void test_user_takeover(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    McpTestClient other = fixture.make_client();
    client.initialize();
    other.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    json inputs;
    AsyncTask task = send_long_inputs(thread_pool, client, inputs);
    wait_for_presses(fixture.backend, 1);
    WallClock start = current_time();
    fixture.backend.user_input(false);
    WallClock took_over = current_time();
    task.wait_and_rethrow_exceptions();
    test_check(seconds_since(start) < 2, "The inputs didn't stop when the user took over.");
    test_check(
        result_text(inputs).find("(the rest were not sent), because the user took control of the controller") != std::string::npos,
        "Wrong error: " + result_text(inputs)
    );
    test_check(fixture.backend.presses().back().time <= took_over, "A press was sent after the user took over.");
    test_check(fixture.backend.release_controller_calls == 0, "The user's input was cancelled.");

    json press = {{"buttons", "A"}, {"observe", false}};
    call_fails(other, "press_buttons", press, "the user has taken control of the controller (they are using the keyboard");
    call_fails(other, "press_buttons", press, "tell the user, and wait until they hand control back to you; don't resume on your own");
    json status = call_ok(other, "switch_status");
    test_check(status["user_has_control"] == true && status["inputs_allowed"] == false, "Wrong status: " + status.dump());
    test_check(status["limits"]["user_control_timeout_s"] == USER_CONTROL_TIMEOUT.count(), "Wrong limits: " + status.dump());
    json cancelled = call_ok(other, "cancel_all_commands_blocking");
    test_check(cancelled["controller_released"] == false && cancelled["note"] == "the user has control of the controller, so it was left alone", "Wrong result: " + cancelled.dump());

    //  They let go; they keep control for the timeout.
    fixture.backend.user_input(true);
    WallClock released_at = current_time();
    call_fails(other, "press_buttons", press, "until they have left the controls alone for " + std::to_string(USER_CONTROL_TIMEOUT.count()) + " s");
    std::this_thread::sleep_until(released_at + USER_CONTROL_TIMEOUT + std::chrono::milliseconds(200));
    call_ok(other, "press_buttons", press);
    test_check(call_ok(other, "switch_status")["user_has_control"] == false, "The user still has control.");

    std::string instructions = app_tool_definitions().instructions();
    test_check(instructions.find("If a tool says the user has taken control, stop sending inputs") != std::string::npos, "The instructions don't say to stop on a takeover.");
}


//  A press being queued holds no lock: the user's input doesn't wait for it,
//  and a program start waits for it to be queued, then ends the call, so no
//  press is queued after the start's state change returns.
void test_direct_inputs_slow_controller(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    fixture.backend.press_delay = std::chrono::milliseconds(500);

    json inputs;
    AsyncTask task = send_long_inputs(thread_pool, client, inputs);
    test_check(poll_until([&]{ return fixture.backend.presses_started == 1; }), "The first press didn't begin.");
    WallClock start = current_time();
    fixture.backend.set_program_state(ProgramState::RUNNING);
    double starting = seconds_since(start);
    WallClock started_at = current_time();
    task.wait_and_rethrow_exceptions();
    std::vector<FakeAgentBackend::FakePress> presses = fixture.backend.presses();
    test_check(presses.size() == 1, "Expected the one press in flight, got " + std::to_string(presses.size()));
    test_check(presses[0].time <= started_at, "A press was queued after the start returned.");
    test_check(starting >= 0.2 && starting < 2, "The start didn't wait for the press being queued: " + std::to_string(starting) + " s");
    test_check(result_text(inputs).find("started, so the program has the controller") != std::string::npos, "Wrong error: " + result_text(inputs));

    //  The user's input never waits for a slow press.
    fixture.backend.set_program_state(ProgramState::STOPPED);
    task = send_long_inputs(thread_pool, client, inputs);
    test_check(poll_until([&]{ return fixture.backend.presses_started == 2; }), "The second call's press didn't begin.");
    start = current_time();
    fixture.backend.user_input(false);
    double taking_over = seconds_since(start);
    task.wait_and_rethrow_exceptions();
    test_check(taking_over < 0.1, "The user's input waited for the agent's press: " + std::to_string(taking_over) + " s");
    test_check(result_text(inputs).find("the user took control of the controller") != std::string::npos, "Wrong error: " + result_text(inputs));
}


struct CountingInputListener : public ControllerInputListener{
    virtual void run_controller_input(ControllerInputState& state) override{
        ++count;
        if (state.is_neutral()){
            ++neutral_count;
        }
    }
    std::atomic<size_t> count{0};
    std::atomic<size_t> neutral_count{0};
};
void test_input_observers(Logger& logger, ThreadPool&){
    TestInputSource source;
    CountingInputListener observer;
    CountingInputListener listener;
    KeyboardInputState keys;
    keys.add(KeyboardKey::KEY_A);

    source.add_observer(observer);
    test_check(!source.has_listeners(), "An observer counts as a listener.");
    source.send(keys);
    test_check(observer.count == 1, "The observer wasn't told.");

    source.add_listener(listener);
    test_check(source.has_listeners(), "The listener doesn't count.");
    source.send(keys);
    test_check(observer.count == 2 && listener.count == 1, "Not both were told.");
    source.remove_listener(listener);
    test_check(!source.has_listeners(), "The removed listener still counts.");
    source.remove_observer(observer);
    source.send(keys);
    test_check(observer.count == 2, "A removed observer was told.");

    //  Now exercise the real tracker. No listener is needed for its clear to
    //  notify the observers. Every such clear must emit one neutral report,
    //  including when the last report was already neutral.
    KeyboardHidTracker& keyboard = global_keyboard_tracker();
    CountingInputListener keyboard_observer;
    CountingInputListener keyboard_listener;
    keyboard.add_observer(keyboard_observer);
    ScopeExit cleanup([&]{
        keyboard.remove_listener(keyboard_listener);
        keyboard.remove_observer(keyboard_observer);
    });
    keyboard.clear_state();
    test_check(poll_until([&]{ return keyboard_observer.count >= 1; }), "A clear didn't notify an observer without a listener.");
    test_check(keyboard_observer.neutral_count == 1, "The first clear didn't report exactly one neutral state.");
    keyboard.clear_state();
    test_check(poll_until([&]{ return keyboard_observer.count >= 2; }), "A clear after neutral didn't notify an observer without a listener.");
    test_check(keyboard_observer.neutral_count == 2, "The second clear didn't report exactly one neutral state.");

    keyboard.add_listener(keyboard_listener);
    QKeyEvent key_press(QEvent::Type::KeyPress, Qt::Key_B, Qt::NoModifier, "b");
    keyboard.on_key_press(&key_press);
    test_check(poll_until([&]{ return keyboard_observer.count >= 3; }), "The real keyboard didn't report a held key.");
    test_check(keyboard_listener.count == 1 && keyboard_listener.neutral_count == 0, "The keyboard listener didn't get only the held key.");
    keyboard.remove_listener(keyboard_listener);
    keyboard.clear_state();
    test_check(poll_until([&]{ return keyboard_observer.count >= 4; }), "The held-key clear didn't notify the observer.");
    test_check(keyboard_observer.neutral_count == 3, "The held-key clear didn't report exactly one neutral state.");
    keyboard.clear_state();
    test_check(poll_until([&]{ return keyboard_observer.count >= 5; }), "A clear after holding was released didn't notify the observer.");
    test_check(keyboard_observer.neutral_count == 4, "The repeated clear didn't report exactly one neutral state.");
    keyboard.remove_observer(keyboard_observer);

    //  The gamepad tracker (Part B) has the same contract: every clear
    //  forces one neutral report, even when the last report was already
    //  neutral. Its first loop iteration also forces one (m_reset starts
    //  true), so the test allows for that extra report rather than counting
    //  from zero.
#ifdef PA_SDL
    GamepadTracker& gamepad = global_gamepad_tracker();
    gamepad.start();
    CountingInputListener gamepad_observer;
    gamepad.add_observer(gamepad_observer);
    ScopeExit gamepad_cleanup([&]{
        gamepad.remove_observer(gamepad_observer);
        gamepad.stop();
    });
    gamepad.clear_state();
    test_check(poll_until([&]{ return gamepad_observer.count >= 1; }), "The gamepad tracker's clear didn't notify an observer.");
    test_check(gamepad_observer.neutral_count >= 1, "The gamepad tracker's clear wasn't a neutral state.");
    gamepad.clear_state();
    test_check(poll_until([&]{ return gamepad_observer.count >= 2; }), "A repeated gamepad clear didn't notify the observer again.");
    test_check(gamepad_observer.count <= 3, "A gamepad clear reported more than one neutral state.");
    test_check(gamepad_observer.neutral_count >= 2, "The gamepad tracker's clears weren't both neutral states.");
#endif
}


//  Focus-out is a neutral state report followed by removal of the tracker's
//  listener. It must not erase user control: an in-flight key-up arriving later
//  would leave the agent believing the user was holding a controller key.
void test_clear_user_control(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});

    TestInputSource source;
    ControllerInputListener& observer = fixture.backend.user_input_observer();
    source.add_observer(observer);
    KeyboardInputState keys;
    keys.add(KeyboardKey::KEY_A);
    source.send(keys);
    test_check(call_ok(client, "switch_status")["user_has_control"] == true, "The held key didn't give the user control.");
    source.clear_state();
    WallClock cleared_at = current_time();
    json status = call_ok(client, "switch_status");
    test_check(status["user_has_control"] == true, "A focus-out neutral report erased user control.");
    call_fails(client, "press_buttons", {{"buttons", "A"}, {"observe", false}}, "until they have left the controls alone for " + std::to_string(USER_CONTROL_TIMEOUT.count()) + " s");
    source.remove_observer(observer);
    std::this_thread::sleep_until(cleared_at + USER_CONTROL_TIMEOUT + std::chrono::milliseconds(200));
    call_ok(client, "press_buttons", {{"buttons", "A"}, {"observe", false}});
    test_check(call_ok(client, "switch_status")["user_has_control"] == false, "The user still has control.");
}


//  When the controller fails a press, the error says so and how many were
//  sent, and also why it couldn't then be released.
void test_direct_input_controller_errors(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    json press = {{"buttons", "A"}, {"repeat", 2}, {"observe", false}};

    fixture.backend.set_controller_errors("the controller isn't connected", "");
    call_fails(client, "press_buttons", press, "the controller isn't connected (0 of 2 presses were sent). The controller was released.");
    fixture.backend.set_controller_errors("the controller isn't connected", PROGRAM_CHANGED_ERROR);
    call_fails(client, "press_buttons", press, "the controller isn't connected (0 of 2 presses were sent). The controller couldn't be released: " + PROGRAM_CHANGED_ERROR);
}


//  A console as the program tracker sees it: video frames from an image,
//  and no controller.
class TrackedTestConsole final : public TrackableConsole, private VideoFeed, private AudioFeed{
public:
    TrackedTestConsole(uint64_t program_id, size_t width, size_t height)
        : m_frame(width, height)
        , m_id(ProgramTracker::instance().add_console(program_id, *this))
    {
        m_frame.fill(0xff000000);
    }
    ~TrackedTestConsole(){
        ProgramTracker::instance().remove_console(m_id);
    }

    virtual VideoFeed& video_feed() noexcept override{ return *this; }
    virtual AudioFeed& audio_feed() noexcept override{ return *this; }
    virtual size_t controllers() const noexcept override{ return 0; }
    virtual ControllerSession& controller(size_t) noexcept override{ std::terminate(); }

private:
    virtual void add_frame_listener(VideoFrameListener&) override{}
    virtual void remove_frame_listener(VideoFrameListener&) override{}
    virtual void reset() override{}
    virtual VideoSnapshot snapshot_latest_blocking() override{ return VideoSnapshot(m_frame.copy(), current_time()); }
    virtual VideoSnapshot snapshot_recent_nonblocking(WallClock) override{ return snapshot_latest_blocking(); }
    virtual double fps_source() const override{ return 30; }
    virtual double fps_display() const override{ return 30; }
    virtual std::vector<AudioSpectrum> spectrums_since(uint64_t) override{ return {}; }
    virtual std::vector<AudioSpectrum> spectrums_latest(size_t) override{ return {}; }
    virtual void add_overlay(uint64_t, size_t, Color) override{}

    ImageRGB32 m_frame;
    const uint64_t m_id;
};


//  The tracker's only console of program "program_id".
uint64_t program_status_console(uint64_t program_id){
    std::map<uint64_t, ProgramTrackingState> programs = ProgramTracker::instance().all_programs();
    auto iter = programs.find(program_id);
    test_check(iter != programs.end() && iter->second.console_ids.size() == 1, "The test program has no console.");
    return iter->second.console_ids[0];
}

//  The production backend's console tools, through the program tracker:
//  screenshots of the open program's console, clear errors without a
//  console or controller, and the app's log. Uses the tracker singleton,
//  so it runs in test_production_backend_with_tracker(), not on its own.
void test_console_tools_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());
    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();
    {
        TrackedTestProgram program(BENCH_SIT, ProgramState::STOPPED);
        call_fails(client, "screenshot", json::object(), "program '" + BENCH_SIT + "' has no console");
        call_fails(client, "press_buttons", {{"buttons", "A"}}, "has no console");

        TrackedTestConsole console(program.id(), 320, 180);
        json result = client.call_tool("screenshot", {{"box", {0, 0, 0.5, 1}}});
        test_check(!result["isError"].get<bool>(), "screenshot failed: " + result_text(result));
        check_png_image(result);
        test_check(result["structuredContent"]["screenshot"]["width"] == 160 && result["structuredContent"]["screenshot"]["frame_height"] == 180, "Wrong screenshot: " + result.dump().substr(0, 500));

        json status = call_ok(client, "switch_status");
        test_check(status["video"]["available"] == true && status["video"]["width"] == 320, "Wrong video: " + status.dump());
        test_check(status["controller"]["ready"] == false && status["controller"]["error"].get<std::string>().find("has no controller") != std::string::npos, "Wrong controller: " + status.dump());

        call_fails(client, "press_buttons", {{"buttons", "A"}, {"observe", false}}, "the program's console has no controller; ask the user to choose one in the program's panel or set the default console in Global Settings' Agent API group (0 of 1 presses were sent). The controller couldn't be released: the program's console has no controller; ask the user to choose one in the program's panel or set the default console in Global Settings' Agent API group");
        json cancelled = call_ok(client, "cancel_all_commands_blocking");
        test_check(
            cancelled["controller_released"] == false && cancelled["note"].get<std::string>().find("the controller wasn't released") != std::string::npos,
            "Wrong result: " + cancelled.dump()
        );

        program.set_state(ProgramState::RUNNING);
        call_fails(client, "press_buttons", {{"buttons", "A"}}, "is running, so direct inputs are refused");
        program.set_state(ProgramState::STOPPED);

        //  Modifier-only keyboard states (the Alt of an Alt-Tab gesture)
        //  do not count as the user taking control of the controller.
        KeyboardInputState alt;
        alt.add(KeyboardKey::KEY_LEFT_ALT);
        backend.user_input_observer().run_controller_input(alt);
        test_check(call_ok(client, "switch_status")["user_has_control"] == false, "A held Alt key took control of the controller.");

        KeyboardInputState alt_ctrl;
        alt_ctrl.add(KeyboardKey::KEY_LEFT_ALT);
        alt_ctrl.add(KeyboardKey::KEY_LEFT_CTRL);
        backend.user_input_observer().run_controller_input(alt_ctrl);
        test_check(call_ok(client, "switch_status")["user_has_control"] == false, "Held Alt+Ctrl keys took control of the controller.");

        //  A modifier plus a real controller key DOES count as user control.
        KeyboardInputState alt_a;
        alt_a.add(KeyboardKey::KEY_LEFT_ALT);
        alt_a.add(KeyboardKey::KEY_A);
        backend.user_input_observer().run_controller_input(alt_a);
        test_check(call_ok(client, "switch_status")["user_has_control"] == true, "Held Alt+A did not take control of the controller.");
        KeyboardInputState released;
        backend.user_input_observer().run_controller_input(released);
        test_check(call_ok(client, "switch_status")["user_has_control"] == true, "Releasing a held key gave up user control.");

        //  The user's keyboard input, as the app's input tracker reports it.
        KeyboardInputState keys;
        keys.add(KeyboardKey::KEY_A);
        backend.user_input_observer().run_controller_input(keys);
        call_fails(client, "press_buttons", {{"buttons", "A"}}, "the user has taken control of the controller");
        test_check(call_ok(client, "switch_status")["user_has_control"] == true, "switch_status doesn't show the user's control.");
    }
    const std::string log_text = call_ok(client, "get_logs", {{"count", 500}})["lines"].dump();
    const std::string start = "User input holding started (source=keyboard), held=KEY_A";
    const std::string end = "User input holding ended (source=keyboard)";
    test_check(log_text.find(start) != std::string::npos, "The holding-state start log was not logged: " + log_text);
    test_check(log_text.find(end) != std::string::npos, "The holding-state release log was not logged: " + log_text);
    {
        //  Removing a console (its panel closing, or a multi-console program
        //  changing its number of consoles) cancels a run_on_console() call
        //  on it, and waits for that call, before the console goes away.
        TrackedTestProgram program(BENCH_SIT, ProgramState::STOPPED);
        std::unique_ptr<TrackedTestConsole> console = std::make_unique<TrackedTestConsole>(program.id(), 64, 32);
        uint64_t console_id = program_status_console(program.id());
        std::atomic<bool> running{false};
        std::atomic<bool> saw_cancel{false};
        std::atomic<bool> returned{false};
        AsyncTask run = thread_pool.dispatch_now_blocking([&]{
            std::string error = ProgramTracker::instance().run_on_console(console_id, [&](TrackableConsole&, Cancellable& cancellable){
                running = true;
                poll_until([&]{ return cancellable.cancelled(); });
                saw_cancel = cancellable.cancelled();
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                returned = true;
            });
            test_check(error.empty(), "run_on_console failed: " + error);
        });
        test_check(poll_until([&]{ return running.load(); }), "The run_on_console() call didn't begin.");
        WallClock start_time = current_time();
        console.reset();
        double removing = seconds_since(start_time);
        test_check(returned, "The console was removed while a run_on_console() call was still using it.");
        run.wait_and_rethrow_exceptions();
        test_check(saw_cancel && removing < 5, "Removing the console didn't cancel the call: " + std::to_string(removing) + " s");
        test_check(!ProgramTracker::instance().run_on_console(console_id, [](TrackableConsole&, Cancellable&){}).empty(), "A removed console still runs calls.");
    }

    const std::string marker = "AgentServer get_logs test line " + std::to_string(current_time().time_since_epoch().count());
    global_logger_tagged().log(marker);
    json logs = call_ok(client, "get_logs", {{"count", 500}});
    bool found = false;
    for (const json& line : logs["lines"]){
        found |= line.get<std::string>().find(marker) != std::string::npos;
    }
    test_check(found, "get_logs doesn't show the app's latest log line.");
}


//  ---- read_box_catalogue and the Box Sorter dry run ----

//  AgentServer_TestBoxCatalogue.json: what Box Sorter writes for two boxes
//  holding test_catalogue_pokemon() (test_box_catalogue_fixture_format()
//  checks that), and what read_box_catalogue returns for it.
std::vector<std::optional<Pokemon::CollectedPokemonInfo>> test_catalogue_pokemon(){
    using Pokemon::CollectedPokemonInfo;
    using Pokemon::PokemonType;
    std::vector<std::optional<CollectedPokemonInfo>> poke_slots(2 * Pokemon::BOX_ROWS * Pokemon::BOX_COLS);
    auto pokemon = [](uint16_t dex, std::string slug, bool shiny, bool alpha, PokemonType primary, PokemonType secondary){
        return CollectedPokemonInfo{
            .preferences = nullptr,
            .dex_number = dex,
            .name_slug = std::move(slug),
            .shiny = shiny,
            .alpha = alpha,
            .primary_type = primary,
            .secondary_type = secondary,
        };
    };
    poke_slots[0] = pokemon(1, "chikorita", false, false, PokemonType::GRASS, PokemonType::NONE);
    poke_slots[1] = pokemon(4, "tepig", true, false, PokemonType::FIRE, PokemonType::NONE);
    poke_slots[3] = pokemon(26, "pikachu", false, true, PokemonType::ELECTRIC, PokemonType::NONE);
    poke_slots[7] = pokemon(154, "garchomp", true, true, PokemonType::DRAGON, PokemonType::GROUND);
    poke_slots[30] = pokemon(85, "flabebe", false, false, PokemonType::FAIRY, PokemonType::NONE);
    poke_slots[59] = pokemon(13, "fletchling", true, false, PokemonType::NORMAL, PokemonType::FLYING);
    return poke_slots;
}

json expected_test_catalogue(const std::string& file_name){
    auto entry = [](int box, int slot, int row, int column, const char* species, const char* name, bool shiny, bool alpha){
        return json{
            {"box", box}, {"slot", slot}, {"row", row}, {"column", column},
            {"species", species}, {"display_name", name}, {"shiny", shiny}, {"alpha", alpha},
        };
    };
    return {
        {"file", file_name},
        {"boxes", 2},
        {"slots", 60},
        {"pokemon", 6},
        {"shiny", 3},
        {"entries", json::array({
            entry(1, 1, 1, 1, "chikorita", "Chikorita", false, false),
            entry(1, 2, 1, 2, "tepig", "Tepig", true, false),
            entry(1, 4, 1, 4, "pikachu", "Pikachu", false, true),
            entry(1, 8, 2, 2, "garchomp", "Garchomp", true, true),
            entry(2, 1, 1, 1, "flabebe", "Flab\xc3\xa9" "b\xc3\xa9", false, false),
            entry(2, 30, 5, 6, "fletchling", "Fletchling", true, false),
        })},
    };
}


//  read_box_catalogue returns a catalogue Box Sorter wrote, by basename.
void test_box_catalogue_read(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    fixture.backend.set_output_file("box_order.json", test_box_catalogue_json_text());
    fixture.backend.set_output_file("agent-boxes_2.json", test_box_catalogue_json_text());

    json result = call_ok(client, "read_box_catalogue", {{"basename", "box_order"}});
    test_check(result == expected_test_catalogue("box_order.json"), "Wrong catalogue: " + result.dump());
    result = call_ok(client, "read_box_catalogue", {{"basename", "agent-boxes_2"}});
    test_check(result == expected_test_catalogue("agent-boxes_2.json"), "Wrong catalogue: " + result.dump());
    test_check(fixture.logger.contains("[AgentServer] Tool call: read_box_catalogue {\"basename\":\"box_order\"}"), "The call was not logged.");

    //  No program needs to be open, and an open one doesn't matter.
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    fixture.backend.set_program_state(ProgramState::RUNNING);
    call_ok(client, "read_box_catalogue", {{"basename", "box_order"}});
}


//  A basename with no catalogue: an error that says how to write one, with
//  the same steps as the tool's description.
void test_box_catalogue_missing(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    fixture.backend.set_output_file("box_order.json", test_box_catalogue_json_text());

    const std::vector<std::string> basenames{"agent_box_catalogue", "box_order-sorted", "Box_Order", std::string(64, 'a')};
    for (const std::string& basename : basenames){
        call_fails(
            client, "read_box_catalogue", {{"basename", basename}},
            "there is no Box Sorter catalogue \"" + basename + "\" (" + basename + ".json) in SerialPrograms' output folder. "
            "Write one with a Box Sorter dry run: open_program \"PokemonLZA:BoxSorter\", "
            "set_options {\"DRY_RUN\": true, \"OUTPUT_FILE\": \"" + basename + "\", \"NUM_BOXES\": <boxes>}, "
            "start_program, then wait_for_program until it has stopped with last_stop \"finished\"; then call read_box_catalogue again"
        );
    }
    test_check(fixture.backend.read_output_file_calls == 4, "The backend was not asked 4 times.");

    bool described = false;
    for (const json& tool : client.list_tools()){
        if (tool["name"] == "read_box_catalogue"){
            described = tool["description"].get<std::string>().find(BOX_SORTER_DRY_RUN_STEPS) != std::string::npos;
        }
    }
    test_check(described, "read_box_catalogue's description doesn't have the dry-run steps: " + BOX_SORTER_DRY_RUN_STEPS);
}


//  Basenames read_box_catalogue refuses, and Box Sorter's OUTPUT_FILE for
//  agents, with the problem each has: paths, "..", drives, extensions, other
//  characters, devices.
std::vector<std::pair<std::string, std::string>> bad_basenames(){
    const std::string not_a_path = "is a path, not a plain name: only SerialPrograms' own output folder is used";
    const std::string characters = "may only have ASCII letters, digits, '_' and '-', at most 64 of them";
    const std::string device = "names a device on Windows, not a file";
    return {
        {"", "is empty"},
        {"box_order.json", "ends with \".json\", which is added to it"},
        {"../box_order.json", not_a_path},
        {"../box_order", not_a_path},
        {"..", not_a_path},
        {"..\\box_order", not_a_path},
        {"sub/box_order", not_a_path},
        {"sub\\box_order", not_a_path},
        {"/box_order", not_a_path},
        {"\\\\server\\share\\box_order", not_a_path},
        {"C:box_order", not_a_path},
        {"C:\\Users\\box_order", not_a_path},
        {"box_order:stream", not_a_path},
        {"box.order", characters},
        {".hidden", characters},
        {"box order", characters},
        {" box_order", characters},
        {"box_order\n", characters},
        {std::string("box\0order", 9), characters},
        {"box*", characters},
        {"%APPDATA%", characters},
        {"~", characters},
        {"Bo\xc3\xaete", characters},
        {std::string(65, 'a'), characters},
        {"CON", device},
        {"nul", device},
        {"Aux", device},
        {"prn", device},
        {"COM1", device},
        {"lpt9", device},
    };
}


//  Anything but a plain, safe basename is refused before the backend reads
//  anything.
void test_box_catalogue_bad_names(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    fixture.backend.set_output_file("box_order.json", test_box_catalogue_json_text());

    for (const auto& item : bad_basenames()){
        call_fails(
            client, "read_box_catalogue", {{"basename", item.first}},
            "basename " + item.second + ". Pass the OUTPUT_FILE Box Sorter's dry run wrote"
        );
    }
    call_fails(client, "read_box_catalogue", json::object(), "basename");
    call_fails(client, "read_box_catalogue", {{"basename", 3}}, "basename");
    call_fails(client, "read_box_catalogue", {{"basename", "box_order"}, {"path", "/"}}, "unknown argument");
    test_check(fixture.backend.read_output_file_calls == 0, "The backend was asked to read a bad name.");

    //  Names close to the refused ones are fine.
    for (const char* basename : {"CONSOLE", "COM", "nul_boxes", "-", "_", "a-b_c"}){
        call_fails(client, "read_box_catalogue", {{"basename", basename}}, "there is no Box Sorter catalogue");
    }
}


//  A file that isn't a Box Sorter catalogue is refused, saying what is wrong
//  by the entry's place, never quoting it; a species PA doesn't know has no
//  display name.
void test_box_catalogue_not_a_catalogue(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    const std::string slot = "{\"box\": 0, \"row\": 0, \"column\": 0}, ";
    const std::vector<std::pair<std::string, std::string>> cases{
        {"", "it isn't valid JSON"},
        {"[{\"box\": 0,", "it isn't valid JSON"},
        {"{\"box\": 0}", "it isn't a JSON array of slots"},
        {"[3]", "entry 1 isn't an object"},
        {"[" + slot + "{\"row\": 0, \"column\": 0}]", "entry 2 has no valid \"box\""},
        {"[{\"box\": -1, \"row\": 0, \"column\": 0}]", "entry 1 has no valid \"box\""},
        {"[{\"box\": 0, \"row\": 5, \"column\": 0}]", "entry 1 has no valid \"row\""},
        {"[{\"box\": 0, \"row\": 0, \"column\": 6}]", "entry 1 has no valid \"column\""},
        {"[{\"box\": 0, \"row\": 0, \"column\": \"1\"}]", "entry 1 has no valid \"column\""},
        {"[{\"box\": 0, \"row\": 0, \"column\": 0, \"name\": \"\", \"shiny\": false, \"alpha\": false}]", "entry 1 has a \"name\" that isn't a species slug"},
        {"[{\"box\": 0, \"row\": 0, \"column\": 0, \"name\": 25, \"shiny\": false, \"alpha\": false}]", "entry 1 has a \"name\" that isn't a species slug"},
        {"[" + slot + slot + "{\"box\": 0, \"row\": 0, \"column\": 0, \"name\": \"pikachu\", \"alpha\": false}]", "entry 3 is a Pokemon with no true/false \"shiny\""},
        {"[{\"box\": 0, \"row\": 0, \"column\": 0, \"name\": \"pikachu\", \"shiny\": 1, \"alpha\": false}]", "entry 1 is a Pokemon with no true/false \"shiny\""},
        {"[{\"box\": 0, \"row\": 0, \"column\": 0, \"name\": \"pikachu\", \"shiny\": true}]", "entry 1 is a Pokemon with no true/false \"alpha\""},
    };
    for (const auto& item : cases){
        fixture.backend.set_output_file("broken.json", item.first);
        call_fails(
            client, "read_box_catalogue", {{"basename", "broken"}},
            "\"broken.json\" isn't a Box Sorter catalogue (" + item.second + "); run Box Sorter again with a dry run (" +
            BOX_SORTER_DRY_RUN_STEPS + "), then call read_box_catalogue"
        );
    }

    fixture.backend.set_output_file("empty.json", "[]");
    json empty = call_ok(client, "read_box_catalogue", {{"basename", "empty"}});
    test_check(
        empty == json{{"file", "empty.json"}, {"boxes", 0}, {"slots", 0}, {"pokemon", 0}, {"shiny", 0}, {"entries", json::array()}},
        "Wrong empty catalogue: " + empty.dump()
    );

    fixture.backend.set_output_file(
        "unknown.json",
        "[{\"box\": 3, \"row\": 4, \"column\": 5, \"name\": \"not-a-species\", \"shiny\": true, \"alpha\": false}]"
    );
    json unknown = call_ok(client, "read_box_catalogue", {{"basename", "unknown"}});
    test_check(
        unknown["boxes"] == 4 && unknown["entries"] == json::array({{
            {"box", 4}, {"slot", 30}, {"row", 5}, {"column", 6},
            {"species", "not-a-species"}, {"display_name", nullptr}, {"shiny", true}, {"alpha", false},
        }}),
        "Wrong catalogue with an unknown species: " + unknown.dump()
    );
}


//  A deeply nested file (about 1 MB, half the size limit) neither overflows
//  the stack nor ends up in the error, wherever the nesting is: a slot, a
//  field that is checked, and one that isn't read.
void test_box_catalogue_deeply_nested(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();

    const size_t depth = 250000;
    const std::string nested = std::string(depth, '[') + std::string(depth, ']');
    const std::string pokemon = "{\"box\": 0, \"row\": 0, \"column\": 0, \"shiny\": false, \"alpha\": false, ";
    const std::vector<std::pair<std::string, std::string>> cases{
        {"[" + nested + "]", "entry 1 isn't an object"},
        {"[" + pokemon + "\"name\": " + nested + "}]", "entry 1 has a \"name\" that isn't a species slug"},
    };
    for (const auto& item : cases){
        fixture.backend.set_output_file("nested.json", item.first);
        json result = client.call_tool("read_box_catalogue", {{"basename", "nested"}});
        std::string text = result_text(result);
        test_check(
            result["isError"].get<bool>() && text.find(item.second) != std::string::npos && text.size() < 1000,
            "Wrong error for a deeply nested file: " + text.substr(0, 1000)
        );
    }

    fixture.backend.set_output_file("nested.json", "[" + pokemon + "\"name\": \"pikachu\", \"gmax\": " + nested + "}]");
    json result = call_ok(client, "read_box_catalogue", {{"basename", "nested"}});
    test_check(result["pokemon"] == 1, "Wrong result for a deeply nested field nothing reads: " + result.dump());
}


//  An agent's whole dry run: open Box Sorter, set it to a dry run with an
//  output basename, start it, wait for it to finish, and read what it wrote.
void test_box_sorter_dry_run(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    const std::string basename = "agent_box_catalogue";

    check_status(call_ok(client, "open_program", {{"identifier", BOX_SORTER}}), BOX_SORTER, "stopped", "");
    test_check(
        get_options_of(client, BOX_SORTER) == json{{"NUM_BOXES", 1}, {"OUTPUT_FILE", "box_order"}, {"DRY_RUN", false}},
        "Wrong default options: " + get_options_of(client, BOX_SORTER).dump()
    );
    json dry_run = {{"DRY_RUN", true}, {"OUTPUT_FILE", basename}, {"NUM_BOXES", 2}};
    json changed = call_ok(client, "set_options", {{"options", dry_run}});
    test_check(changed["options"] == dry_run, "set_options: wrong result: " + changed.dump());
    test_check(get_options_of(client, BOX_SORTER) == dry_run, "The dry run options didn't stick.");

    check_changed(call_ok(client, "start_program"), true);

    //  What Box Sorter does: catalogue the boxes, and move nothing as it is a
    //  dry run.
    AsyncTask run = after_status_read(thread_pool, fixture.backend.program_status_calls, [&]{
        FakeBoxSorterOptions& options = fixture.backend.box_sorter_options;
        test_check((bool)options.DRY_RUN, "Box Sorter was started without a dry run.");
        fixture.backend.set_output_file((std::string)options.OUTPUT_FILE + ".json", test_box_catalogue_json_text());
        fixture.backend.set_program_stats("Pokemon: 6, Empty Slots: 54, Compares: 0, Swaps: 0");
        fixture.backend.end_program_run(ProgramStopReason::FINISHED, "");
    });
    json result = call_ok(client, "wait_for_program", {{"timeout_s", 30}});
    run.wait_and_rethrow_exceptions();
    check_status(result, BOX_SORTER, "stopped", "Pokemon: 6, Empty Slots: 54, Compares: 0, Swaps: 0");
    check_last_stop(result, "finished", "");

    json catalogue = call_ok(client, "read_box_catalogue", {{"basename", basename}});
    test_check(catalogue == expected_test_catalogue(basename + ".json"), "Wrong catalogue: " + catalogue.dump());
}


//  Agents can't run Box Sorter without a dry run, nor have it write its
//  catalogue anywhere but under a plain basename: set_options refuses such
//  changes, changing nothing, and start_program refuses to start it with
//  such options (e.g. ones the user set in the panel). With a dry run and
//  a plain basename, it starts.
void test_box_sorter_agent_rules(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    call_ok(client, "open_program", {{"identifier", BOX_SORTER}});
    const json defaults = get_options_of(client, BOX_SORTER);
    const std::string started = "program '" + BOX_SORTER + "' wasn't started:\n- ";
    const std::string dry_run = "option 'DRY_RUN' must be true for agents: Box Sorter without a dry run moves Pokemon. "
        "Set it with set_options {\"DRY_RUN\": true}";
    const std::string path_problem = "is a path, not a plain name: only SerialPrograms' own output folder is used";
    auto output_file = [](const std::string& problem){
        return "option 'OUTPUT_FILE' " + problem + ". For agents it must be a basename read_box_catalogue can read";
    };

    //  Its default isn't a dry run.
    call_fails(client, "start_program", json::object(), started + dry_run);

    call_fails(client, "set_options", {{"options", {{"DRY_RUN", false}}}}, "set_options changed nothing: " + dry_run);
    call_fails(client, "set_options", {{"options", {{"DRY_RUN", "true"}}}}, "set_options changed nothing: " + dry_run);
    call_fails(client, "set_options", {{"options", {{"DRY_RUN", 1}}}}, "set_options changed nothing: " + dry_run);
    call_fails(client, "set_options", {{"options", {{"DRY_RUN", nullptr}}}}, "set_options changed nothing: " + dry_run);
    for (const auto& item : bad_basenames()){
        call_fails(
            client, "set_options", {{"options", {{"DRY_RUN", true}, {"OUTPUT_FILE", item.first}}}},
            "set_options changed nothing: " + output_file(item.second)
        );
    }
    call_fails(
        client, "set_options", {{"options", {{"OUTPUT_FILE", 3}}}},
        "set_options changed nothing: option 'OUTPUT_FILE' must be a catalogue basename"
    );
    set_options_fails(
        client, {{"DRY_RUN", false}, {"OUTPUT_FILE", "../box_order"}},
        {"set_options changed nothing (2 problems):", "- " + dry_run, "- " + output_file(path_problem)}
    );
    test_check(fixture.backend.set_options_calls == 0, "The backend was asked to break a rule.");
    test_check(get_options_of(client, BOX_SORTER) == defaults, "A refused change changed the options.");

    //  Options the user set in the panel.
    fixture.backend.box_sorter_options.DRY_RUN = true;
    fixture.backend.box_sorter_options.OUTPUT_FILE.set("C:\\Users\\box_order");
    call_fails(client, "start_program", json::object(), started + output_file(path_problem));
    fixture.backend.box_sorter_options.DRY_RUN = false;
    call_fails(client, "start_program", json::object(), started + dry_run + "\n- " + output_file(path_problem));
    check_status(call_ok(client, "program_status"), BOX_SORTER, "stopped", "");

    //  Allowed: a dry run with a plain basename.
    call_ok(client, "set_options", {{"options", {{"DRY_RUN", true}, {"OUTPUT_FILE", "agent_box_catalogue"}}}});
    check_status(call_ok(client, "start_program"), BOX_SORTER, "running", "");
    fixture.backend.end_program_run(ProgramStopReason::FINISHED, "");

    //  Other programs have no such rules.
    call_ok(client, "open_program", {{"identifier", BENCH_SIT}});
    check_changed(call_ok(client, "start_program"), true);
}


//  Concurrent tool calls can't start Box Sorter without a dry run. A change
//  checked for one program is refused if another is open by the time it
//  would be made (here, Box Sorter opened by another call meanwhile), and
//  Box Sorter checks its options as it starts, so a change made just before
//  (here, by the user) is seen too.
void test_box_sorter_agent_rules_races(Logger& logger, ThreadPool& thread_pool){
    AgentServiceFixture fixture(logger, thread_pool);
    McpTestClient client = fixture.make_client();
    client.initialize();
    fixture.backend.box_sorter_options.DRY_RUN = true;     //  as its saved settings had it

    //  A change for Fast Travel To (which has no rules) lands after another
    //  call opened Box Sorter.
    call_ok(client, "open_program", {{"identifier", FAKE_FAST_TRAVEL_TO}});
    fixture.backend.before_set_options = [&]{
        fixture.backend.open_program(BOX_SORTER);
    };
    call_fails(client, "set_options", {{"options", {{"DRY_RUN", false}}}}, PROGRAM_CHANGED_ERROR);
    fixture.backend.before_set_options = nullptr;
    check_status(call_ok(client, "program_status"), BOX_SORTER, "stopped", "");
    test_check((bool)fixture.backend.box_sorter_options.DRY_RUN, "A change for another program reached Box Sorter.");

    //  Box Sorter's dry run is switched off just before it starts.
    fixture.backend.before_start_program = [&]{
        fixture.backend.box_sorter_options.DRY_RUN = false;
    };
    call_fails(
        client, "start_program", json::object(),
        "program '" + BOX_SORTER + "' wasn't started:\n- option 'DRY_RUN' must be true for agents"
    );
    fixture.backend.before_start_program = nullptr;
    check_status(call_ok(client, "program_status"), BOX_SORTER, "stopped", "");

    //  Another program is opened just before the start: the agent is told
    //  so as it is, not as a start that failed.
    fixture.backend.before_start_program = [&]{
        fixture.backend.open_program(BENCH_SIT);
    };
    json result = client.call_tool("start_program");
    fixture.backend.before_start_program = nullptr;
    test_check(
        result["isError"].get<bool>() && result_text(result) == PROGRAM_CHANGED_ERROR,
        "start_program should fail with PROGRAM_CHANGED_ERROR alone: " + result.dump()
    );
}


//  The production backend: the program tracker passes the start check to
//  the program, which refuses Box Sorter without a dry run and starts it
//  with one. Uses the tracker singleton: see
//  test_production_backend_with_tracker().
void test_box_sorter_agent_rules_production_backend(Logger& logger, ThreadPool& thread_pool){
    CapturingLogger log(logger);
    ProgramBackend backend;
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());
    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();

    TrackedTestProgram open(BOX_SORTER, ProgramState::STOPPED);
    open.start_options = from_nlohmann(json{{"NUM_BOXES", 1}, {"OUTPUT_FILE", "box_order"}, {"DRY_RUN", false}});
    call_fails(
        client, "start_program", json::object(),
        "program '" + BOX_SORTER + "' wasn't started:\n- option 'DRY_RUN' must be true for agents"
    );
    open.start_options = from_nlohmann(json{{"NUM_BOXES", 1}, {"OUTPUT_FILE", "box_order"}, {"DRY_RUN", true}});
    check_changed(call_ok(client, "start_program"), true);
    test_check(open.start_calls == 2, "The tracked program wasn't asked twice.");
}


//  The real Box Sorter has the fake one's options, with the same defaults
//  and saved forms, so the dry run above is the real one's.
void test_box_sorter_program_options(Logger&, ThreadPool&){
    NintendoSwitch::PokemonLZA::BoxSorter program;
    FakeBoxSorterOptions fake;
    json real_options = to_nlohmann(program.to_json());
    json fake_options = to_nlohmann(fake.to_json());
    for (auto iter = fake_options.begin(); iter != fake_options.end(); ++iter){
        test_check(
            real_options.contains(iter.key()) && real_options[iter.key()] == iter.value(),
            "Box Sorter's " + iter.key() + " isn't " + iter.value().dump() + ": " + real_options.dump()
        );
    }

    JsonValue dry_run = from_nlohmann(json{{"DRY_RUN", true}, {"OUTPUT_FILE", "agent_box_catalogue"}, {"NUM_BOXES", 2}});
    std::vector<std::string> errors = apply_option_changes(program.options(), *dry_run.to_object(), [&]{
        return program.check_validity();
    });
    test_check(errors.empty(), "Box Sorter refused the dry run options: " + json(errors).dump());
    json changed = to_nlohmann(program.to_json());
    test_check(
        changed["DRY_RUN"] == true && changed["OUTPUT_FILE"] == "agent_box_catalogue" && changed["NUM_BOXES"] == 2,
        "Box Sorter didn't take the dry run options: " + changed.dump()
    );
}


//  A folder of its own for one test, removed when it ends.
class TestFolder{
public:
    TestFolder()
        : path(ProgramBackend::program_output_folder() + "AgentServerTest-" + random_hex(8) + "/")
    {
        Filesystem::create_directories(path);
    }
    ~TestFolder(){
        try{
            Filesystem::remove_all(path);
        }catch (const std::exception&){}
    }

    const std::string path;     //  ends with '/'
};


//  Writes exactly "text" to "path".
void write_test_file(const std::string& path, const std::string& text){
    FileIO file(path, FileMode::WRITE | FileMode::BINARY);
    test_check(file.is_open() && file.write(text) == text.size(), "Can't write " + path);
}


//  The fixture is in Box Sorter's real format, byte for byte (with a UTF-8
//  byte order mark and CRLF line endings): what save_boxes_data_to_json(),
//  which Box Sorter writes its catalogue with, writes for
//  test_catalogue_pokemon().
void test_box_catalogue_fixture_format(Logger&, ThreadPool&){
    TestFolder folder;
    Pokemon::save_boxes_data_to_json(test_catalogue_pokemon(), folder.path + "box_order.json");
    std::string written = file_to_string(folder.path + "box_order.json");
    test_check(
        written == test_box_catalogue_json_text(),
        "AgentServer_TestBoxCatalogue.json isn't what Box Sorter writes now:\n" + written
    );
}


//  The production backend reads catalogues from its output folder (a test
//  folder here, not the app's): the one Box Sorter wrote, no other file, and
//  nothing that isn't a small file. Its ProgramBackend listens to the
//  tracker singleton: see test_production_backend_with_tracker().
void test_box_catalogue_production_backend(Logger& logger, ThreadPool& thread_pool){
    TestFolder folder;
    CapturingLogger log(logger);
    ProgramBackend backend(folder.path);
    AgentService service(log, thread_pool, backend);
    start_on_free_port(service, AgentServiceFixture::default_config());
    McpTestClient client(thread_pool, service.status().port, TEST_ACCESS_TOKEN);
    client.initialize();

    call_fails(client, "read_box_catalogue", {{"basename", "box_order"}}, "there is no Box Sorter catalogue \"box_order\"");
    Pokemon::save_boxes_data_to_json(test_catalogue_pokemon(), folder.path + "box_order.json");
    json catalogue = call_ok(client, "read_box_catalogue", {{"basename", "box_order"}});
    test_check(catalogue == expected_test_catalogue("box_order.json"), "Wrong catalogue: " + catalogue.dump());

    //  Not a file.
    Filesystem::create_directories(folder.path + "folder.json/");
    call_fails(client, "read_box_catalogue", {{"basename", "folder"}}, "\"folder.json\" in SerialPrograms' output folder isn't a file");

    //  At most MAX_OUTPUT_FILE_BYTES.
    write_test_file(folder.path + "largest.json", "[" + std::string(MAX_OUTPUT_FILE_BYTES - 2, ' ') + "]");
    call_ok(client, "read_box_catalogue", {{"basename", "largest"}});
    write_test_file(folder.path + "too_large.json", "[" + std::string(MAX_OUTPUT_FILE_BYTES - 1, ' ') + "]");
    call_fails(client, "read_box_catalogue", {{"basename", "too_large"}}, "\"too_large.json\" in SerialPrograms' output folder is larger than 2 MB");

    //  The backend itself reads only plain file names in its folder.
    for (const char* name : {"", "../box_order.json", "sub/box_order.json", "/box_order.json"}){
        bool refused = false;
        try{
            backend.read_output_file(name);
        }catch (const AgentToolError&){
            refused = true;
        }
        test_check(refused, std::string("The production backend read \"") + name + "\".");
    }
}


//  The tests that use the program tracker singleton, one after the other:
//  the tests run in parallel.
void test_production_backend_with_tracker(Logger& logger, ThreadPool& thread_pool){
    test_open_program_production_backend(logger, thread_pool);
    test_start_stop_wait_production_backend(logger, thread_pool);
    test_options_production_backend(logger, thread_pool);
    test_fast_travel_production_backend(logger, thread_pool);
    test_console_tools_production_backend(logger, thread_pool);
    test_box_catalogue_production_backend(logger, thread_pool);
    test_box_sorter_agent_rules_production_backend(logger, thread_pool);
}


//  ---- apply_option_changes() on its own ----

//  An option whose load_json() throws for the value "throw", as a broken
//  option or listener might.
class ThrowingOption : public ConfigOption{
public:
    //  No UI: the tests don't show it.
    virtual UiWrapper make_ui_component(void*) override{
        return UiWrapper();
    }
    virtual JsonValue to_json() const override{
        return JsonValue(m_value);
    }
    virtual void load_json(const JsonValue& json) override{
        const std::string* value = json.to_string();
        if (value == nullptr){
            return;
        }
        if (*value == "throw"){
            throw std::runtime_error("broken option");
        }
        m_value = *value;
    }

private:
    std::string m_value = "ok";
};

class ChangeTestOptions : public BatchOption{
public:
    ChangeTestOptions()
        : BatchOption(LockMode::UNLOCK_WHILE_RUNNING)
        , A("A", LockMode::UNLOCK_WHILE_RUNNING, 1, 0, 100)
        , B("B", LockMode::UNLOCK_WHILE_RUNNING, 2, 0, 100)
        , C("C", LockMode::UNLOCK_WHILE_RUNNING, 3, 0, 100)
    {
        PA_ADD_OPTION(A);
        PA_ADD_OPTION(B);
        PA_ADD_OPTION(C);
        PA_ADD_OPTION(Z_THROWING);
    }

    SimpleIntegerOption<uint32_t> A;
    SimpleIntegerOption<uint32_t> B;
    SimpleIntegerOption<uint32_t> C;
    ThrowingOption Z_THROWING;
};

//  Sets B to 99 whenever A changes, as programs' listeners update one option
//  from another.
class SetBWhenAChanges : public ConfigOption::Listener{
public:
    explicit SetBWhenAChanges(ChangeTestOptions& options)
        : m_options(options)
    {
        m_options.A.add_listener(*this);
    }
    ~SetBWhenAChanges(){
        m_options.A.remove_listener(*this);
    }
    virtual void on_config_value_changed(void*) override{
        m_options.B.set(99);
    }

private:
    ChangeTestOptions& m_options;
};


//  If loading the changes throws, the options are put back and the failure
//  is reported.
void test_apply_option_changes_exception(Logger&, ThreadPool&){
    ChangeTestOptions options;
    const JsonValue before = options.to_json();

    //  A is loaded before Z_THROWING throws.
    JsonValue changes = from_nlohmann(json{{"A", 5}, {"Z_THROWING", "throw"}});
    std::vector<std::string> errors = apply_option_changes(options, *changes.to_object(), nullptr);
    test_check(
        errors == std::vector<std::string>{"changing the options failed: broken option"},
        "Wrong errors: " + json(errors).dump()
    );
    test_check(options.to_json() == before, "The options were not put back: " + options.to_json().dump());
}


//  An option a listener changed is put back too, though the update didn't
//  name it; when the update succeeds, the listener's change stays.
void test_apply_option_changes_listener(Logger&, ThreadPool&){
    ChangeTestOptions options;
    SetBWhenAChanges listener(options);
    const JsonValue before = options.to_json();

    JsonValue rejected = from_nlohmann(json{{"A", 5}, {"C", 5000}});
    std::vector<std::string> errors = apply_option_changes(options, *rejected.to_object(), nullptr);
    test_check(
        errors.size() == 1 && errors[0].starts_with("option 'C' can't hold 5000"),
        "Wrong errors: " + json(errors).dump()
    );
    test_check(options.to_json() == before, "The options were not put back: " + options.to_json().dump());

    JsonValue accepted = from_nlohmann(json{{"A", 5}});
    errors = apply_option_changes(options, *accepted.to_object(), nullptr);
    test_check(errors.empty(), "A valid change was rejected: " + json(errors).dump());
    test_check(options.A == 5u && options.B == 99u && options.C == 3u, "Wrong options after the change: " + options.to_json().dump());
}


}



//  The staleness safety net: a held state stops blocking the agent once it
//  has gone stale (no new input report for the window), but a live user who
//  keeps re-reporting keeps their control.
void test_user_holding_stale_net(Logger&, ThreadPool&){
    StateChangeSignal wake;
    //  A short window keeps the test fast in CI; production uses
    //  USER_HOLDING_STALE_AFTER (30 s).
    AgentInputControl control(wake, std::chrono::seconds(1));

    control.on_user_input(false);
    test_check(!control.user_control_error().empty(), "A fresh hold does not block the agent.");

    bool stale = poll_until([&]{
        return control.user_control_error().empty();
    });
    test_check(stale, "A held state that stopped reporting is still blocking the agent after the staleness window.");

    //  A live user who re-reports keeps their control.
    control.on_user_input(false);
    test_check(!control.user_control_error().empty(), "A re-reported hold does not block the agent.");
}


void add_tests_AgentServer(UnitTestDatabase& database, ThreadPool& thread_pool){
    database.add<AgentServerTest>("AgentServer - Tool definitions match the implementations", thread_pool, test_tool_definitions_match_implementations);
    database.add<AgentServerTest>("AgentServer - Default console devices", thread_pool, test_default_console_devices);
    database.add<AgentServerTest>("AgentServer - Default console settings line", thread_pool, test_default_console_line);
    database.add<AgentServerTest>("AgentServer - Default console fill", thread_pool, test_default_console_fill);
    database.add<AgentServerTest>("AgentServer - MCP handshake and tool list", thread_pool, test_handshake_and_tool_list);
    database.add<AgentServerTest>("AgentServer - list_programs", thread_pool, test_list_programs);
    database.add<AgentServerTest>("AgentServer - list_programs with the app's program lists", thread_pool, test_list_programs_production_backend);
    database.add<AgentServerTest>("AgentServer - open_program", thread_pool, test_open_program);
    database.add<AgentServerTest>("AgentServer - open_program with an unknown identifier", thread_pool, test_open_program_unknown);
    database.add<AgentServerTest>("AgentServer - open_program while a program runs", thread_pool, test_open_program_while_running);
    database.add<AgentServerTest>("AgentServer - program_status", thread_pool, test_program_status);
    database.add<AgentServerTest>("AgentServer - open_program, program_status, start, stop, wait, get_options, set_options, Fast Travel To and the console tools through the program tracker", thread_pool, test_production_backend_with_tracker);
    database.add<AgentServerTest>("AgentServer - Bearer token required", thread_pool, test_bearer_token);
    database.add<AgentServerTest>("AgentServer - Host check and allow-list", thread_pool, test_host_check);
    database.add<AgentServerTest>("AgentServer - Origin check", thread_pool, test_origin_check);
    database.add<AgentServerTest>("AgentServer - Concurrent connections", thread_pool, test_concurrent_connections);
    database.add<AgentServerTest>("AgentServer - Service start, restart and stop", thread_pool, test_service_lifecycle);
    database.add<AgentServerTest>("AgentServer - Missing or empty Host header", thread_pool, test_missing_host);
    database.add<AgentServerTest>("AgentServer - Idle sessions expire", thread_pool, test_idle_session_expiry);
    database.add<AgentServerTest>("AgentServer - start_program and stop_program", thread_pool, test_start_stop_program);
    database.add<AgentServerTest>("AgentServer - start_program refused, stop_program while stopping", thread_pool, test_start_stop_refused);
    database.add<AgentServerTest>("AgentServer - wait_for_program returns on a change", thread_pool, test_wait_for_program_change);
    database.add<AgentServerTest>("AgentServer - wait_for_program timeout", thread_pool, test_wait_for_program_timeout);
    database.add<AgentServerTest>("AgentServer - wait_for_program timeout above the cap", thread_pool, test_wait_for_program_clamped);
    database.add<AgentServerTest>("AgentServer - wait_for_program ends when the service stops", thread_pool, test_wait_for_program_service_stop);
    database.add<AgentServerTest>("AgentServer - get_options", thread_pool, test_get_options);
    database.add<AgentServerTest>("AgentServer - set_options round trip", thread_pool, test_set_options_round_trip);
    database.add<AgentServerTest>("AgentServer - set_options partial update", thread_pool, test_set_options_partial);
    database.add<AgentServerTest>("AgentServer - set_options with invalid values", thread_pool, test_set_options_invalid);
    database.add<AgentServerTest>("AgentServer - set_options with unknown names", thread_pool, test_set_options_unknown);
    database.add<AgentServerTest>("AgentServer - set_options while running or with no program", thread_pool, test_set_options_refused);
    database.add<AgentServerTest>("AgentServer - set_options with a program's own validity rule", thread_pool, test_set_options_program_validity);
    database.add<AgentServerTest>("AgentServer - apply_option_changes puts the options back after an exception", thread_pool, test_apply_option_changes_exception);
    database.add<AgentServerTest>("AgentServer - apply_option_changes puts back options a listener changed", thread_pool, test_apply_option_changes_listener);
    database.add<AgentServerTest>("AgentServer - list_locations", thread_pool, test_list_locations);
    database.add<AgentServerTest>("AgentServer - Fast Travel To trip", thread_pool, test_fast_travel_trip);
    database.add<AgentServerTest>("AgentServer - Fast Travel To rejects unknown destinations", thread_pool, test_fast_travel_unknown_destination);
    database.add<AgentServerTest>("AgentServer - Fast Travel To not found and pursued", thread_pool, test_fast_travel_errors);
    database.add<AgentServerTest>("AgentServer - Fast Travel To program's options", thread_pool, test_fast_travel_program_options);
    database.add<AgentServerTest>("AgentServer - Input vocabulary test cases", thread_pool, test_input_step_cases);
    database.add<AgentServerTest>("AgentServer - screenshot", thread_pool, test_screenshot);
    database.add<AgentServerTest>("AgentServer - read_text", thread_pool, test_read_text);
    database.add<AgentServerTest>("AgentServer - wait_and_observe", thread_pool, test_wait_and_observe);
    database.add<AgentServerTest>("AgentServer - switch_status", thread_pool, test_switch_status);
    database.add<AgentServerTest>("AgentServer - get_logs", thread_pool, test_get_logs);
    database.add<AgentServerTest>("AgentServer - press_buttons, move_stick and run_inputs", thread_pool, test_direct_inputs);
    database.add<AgentServerTest>("AgentServer - Direct inputs refused while a program runs", thread_pool, test_direct_inputs_refused_while_running);
    database.add<AgentServerTest>("AgentServer - Direct inputs over the per-call cap", thread_pool, test_direct_input_cap);
    database.add<AgentServerTest>("AgentServer - cancel_all_commands_blocking", thread_pool, test_cancel_direct_inputs);
    database.add<AgentServerTest>("AgentServer - Direct inputs and start_program", thread_pool, test_direct_inputs_and_program_start);
    database.add<AgentServerTest>("AgentServer - A program start during a long hold", thread_pool, test_direct_inputs_program_start_mid_hold);
    database.add<AgentServerTest>("AgentServer - The user takes control", thread_pool, test_user_takeover);
    database.add<AgentServerTest>("AgentServer - A focus-out clear does not take control away", thread_pool, test_clear_user_control);
    database.add<AgentServerTest>("AgentServer - A slow controller holds up neither the user nor a start for long", thread_pool, test_direct_inputs_slow_controller);
    database.add<AgentServerTest>("AgentServer - Input observers do not count as controller listeners", thread_pool, test_input_observers);
    database.add<AgentServerTest>("AgentServer - Controller errors during direct inputs", thread_pool, test_direct_input_controller_errors);
    database.add<AgentServerTest>("AgentServer - Direct inputs end when the service stops", thread_pool, test_direct_inputs_service_stop);
    database.add<AgentServerTest>("AgentServer - read_box_catalogue", thread_pool, test_box_catalogue_read);
    database.add<AgentServerTest>("AgentServer - read_box_catalogue with no such catalogue", thread_pool, test_box_catalogue_missing);
    database.add<AgentServerTest>("AgentServer - read_box_catalogue refuses bad basenames", thread_pool, test_box_catalogue_bad_names);
    database.add<AgentServerTest>("AgentServer - read_box_catalogue refuses files that aren't catalogues", thread_pool, test_box_catalogue_not_a_catalogue);
    database.add<AgentServerTest>("AgentServer - read_box_catalogue with a deeply nested file", thread_pool, test_box_catalogue_deeply_nested);
    database.add<AgentServerTest>("AgentServer - Box Sorter dry run", thread_pool, test_box_sorter_dry_run);
    database.add<AgentServerTest>("AgentServer - Box Sorter only with a dry run and a plain OUTPUT_FILE", thread_pool, test_box_sorter_agent_rules);
    database.add<AgentServerTest>("AgentServer - Box Sorter's rules hold for concurrent changes", thread_pool, test_box_sorter_agent_rules_races);
    database.add<AgentServerTest>("AgentServer - Box Sorter program's options", thread_pool, test_box_sorter_program_options);
    database.add<AgentServerTest>("AgentServer - Box catalogue fixture is in Box Sorter's format", thread_pool, test_box_catalogue_fixture_format);
    database.add<AgentServerTest>("AgentServer - ProgramFinishedException keeps its message", thread_pool, test_program_finished_exception_message);
    database.add<AgentServerTest>("AgentServer - The staleness net stops a stale hold blocking the agent", thread_pool, test_user_holding_stale_net);
}



}
}
