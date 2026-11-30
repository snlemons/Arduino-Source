/*  Agent Server: Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include "Common/Cpp/Json/JsonObject.h"
#include "Common/Cpp/Json/JsonTools.h"
#include "Integrations/ProgramTrackerInterfaces.h"
#include "VideoGames/PokemonLZA/Resources/PokemonLZA_TravelSpotNames.h"
#include "AgentServer_Backend.h"
#include "AgentServer_ConsoleTools.h"
#include "AgentServer_BoxCatalogue.h"
#include "AgentServer_OptionRules.h"
#include "AgentServer_Tools.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;



namespace{

using ToolFunction = McpToolResult (*)(AgentBackend& backend, const json& arguments);


McpToolResult tool_list_programs(AgentBackend& backend, const json&){
    json programs = json::array();
    for (const AgentProgramInfo& program : backend.list_programs()){
        programs.push_back({
            {"identifier", program.identifier},
            {"display_name", program.display_name},
            {"category", program.category},
            {"section", program.section},
        });
    }
    size_t count = programs.size();
    return McpToolResult::json_object({
        {"programs", std::move(programs)},
        {"count", count},
    });
}


//  e.g. "2026-11-29T10:15:00.123Z"
std::string utc_time_string(WallClock time){
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::floor<std::chrono::milliseconds>(time));
}

const char* stop_reason_name(ProgramStopReason reason){
    switch (reason){
    case ProgramStopReason::FINISHED:
        return "finished";
    case ProgramStopReason::STOPPED:
        return "stopped";
    case ProgramStopReason::PROGRAM_ERROR:
        return "error";
    }
    return "unknown";
}

json program_status_json(const AgentProgramStatus& status){
    json last_stop;     //  null
    if (status.last_stop){
        last_stop = {
            {"reason", stop_reason_name(status.last_stop->reason)},
            {"message", status.last_stop->message},
            {"time", utc_time_string(status.last_stop->time)},
        };
    }
    return {
        {"identifier", status.identifier},
        {"state", program_state_name(status.state)},
        {"stats", status.stats},
        {"last_state_change", utc_time_string(status.last_state_change)},
        {"last_stop", std::move(last_stop)},
    };
}

McpToolResult program_status_result(const AgentProgramStatus& status){
    return McpToolResult::json_object(program_status_json(status));
}


McpToolResult tool_open_program(AgentBackend& backend, const json& arguments){
    std::string identifier = arguments["identifier"].get<std::string>();
    std::vector<AgentProgramInfo> programs = backend.list_programs();
    bool known = std::any_of(programs.begin(), programs.end(), [&](const AgentProgramInfo& program){
        return program.identifier == identifier;
    });
    if (!known){
        throw AgentToolError("unknown program identifier '" + identifier + "'; list_programs lists the identifiers");
    }
    backend.open_program(identifier);
    return program_status_result(open_program_status(backend));
}

McpToolResult tool_program_status(AgentBackend& backend, const json&){
    return program_status_result(open_program_status(backend));
}


//  start_program and stop_program: the open program's status after the
//  call, "changed" (whether the call changed anything) and, if it didn't, a
//  "note" that says why.
McpToolResult start_stop_result(const AgentBackend& backend, const std::string& unchanged_note){
    json result = program_status_json(open_program_status(backend));
    result["changed"] = unchanged_note.empty();
    if (!unchanged_note.empty()){
        result["note"] = unchanged_note;
    }
    return McpToolResult::json_object(std::move(result));
}

McpToolResult tool_start_program(AgentBackend& backend, const json&){
    AgentProgramStatus status = open_program_status(backend);
    const std::string program = program_name(status.identifier);
    switch (status.state){
    case ProgramState::RUNNING:
        return start_stop_result(backend, program + " is already running; nothing changed");
    case ProgramState::STOPPING:
        throw AgentToolError(program + " is stopping; call wait_for_program until it has stopped, then start it again");
    case ProgramState::NOT_READY:
        throw AgentToolError(program + " is still loading; call wait_for_program until it is stopped, then start it");
    case ProgramState::STOPPED:
        break;
    }
    //  Refused while the agent's direct inputs are being sent, and keeps new
    //  ones from beginning while the program starts.
    AgentInputControl::ProgramStart start(backend.input_control());

    //  The program checks its options against the rules for agents
    //  (AgentServer_OptionRules.h) as it starts, under the lock its option
    //  changes take, so no change can come between the check and the start.
    //  The check's answer comes back as the start's error; "refused" tells
    //  it apart from the program's own.
    PreStartCheck check;
    bool refused = false;
    if (has_agent_option_rules(status.identifier)){
        check = [&](const JsonValue& options){
            std::string problems;
            for (const std::string& problem : agent_options_problems(status.identifier, to_nlohmann(options))){
                problems += "\n- " + problem;
            }
            refused = !problems.empty();
            return problems;
        };
    }
    try{
        backend.start_program(status.program_id, check);
    }catch (const AgentToolError& e){
        if (refused){
            throw AgentToolError(program + " wasn't started:" + e.what());
        }
        if (e.what() == PROGRAM_CHANGED_ERROR){
            throw;
        }
        throw AgentToolError(
            program + " didn't start: \"" + e.what() + "\". "
            "Check its options and its console setup; if you can't fix what this names, ask the user."
        );
    }
    return start_stop_result(backend, "");
}

McpToolResult tool_stop_program(AgentBackend& backend, const json&){
    AgentProgramStatus status = open_program_status(backend);
    const std::string program = program_name(status.identifier);
    switch (status.state){
    case ProgramState::STOPPED:
    case ProgramState::NOT_READY:
        return start_stop_result(backend, program + " isn't running; nothing changed");
    case ProgramState::STOPPING:
        return start_stop_result(backend, program + " is already stopping; wait_for_program returns when it has stopped");
    case ProgramState::RUNNING:
        break;
    }
    try{
        backend.stop_program(status.program_id);
    }catch (const AgentToolError& e){
        throw AgentToolError(program + " didn't stop: \"" + e.what() + "\". Call program_status to see its state.");
    }
    return start_stop_result(backend, "");
}


//  The longest wait_for_program waits; longer timeouts are clamped to it. It
//  stays under the 300 s read timeout of common MCP clients (e.g. the
//  official Python SDK), which would otherwise give up first.
const double MAX_WAIT_S = 240;

//  Whether "now" is another program than "before", or its state changed
//  (every change of state moves last_state_change).
bool open_program_changed(const AgentProgramStatus& before, const AgentProgramStatus& now){
    return now.program_id != before.program_id
        || now.state != before.state
        || now.last_state_change != before.last_state_change;
}

McpToolResult tool_wait_for_program(AgentBackend& backend, const json& arguments){
    double requested = arguments["timeout_s"].get<double>();
    double timeout_s = std::min(requested, MAX_WAIT_S);
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::duration<double>(timeout_s));

    //  Count the changes before reading the state, so none is missed.
    StateChangeSignal& changes = backend.program_state_changes();
    uint64_t since = changes.changes();
    AgentProgramStatus before = open_program_status(backend);

    //  Changes of other programs (e.g. while a panel replaces another) wake
    //  the wait too; wait on until the open program changes.
    AgentProgramStatus after = before;
    while (!open_program_changed(before, after)){
        std::chrono::steady_clock::duration left = deadline - std::chrono::steady_clock::now();
        if (left <= std::chrono::steady_clock::duration::zero()){
            break;
        }
        StateChangeSignal::WaitResult wait = changes.wait_since(
            since, std::chrono::ceil<std::chrono::milliseconds>(left)
        );
        if (wait == StateChangeSignal::WaitResult::CANCELLED){
            throw AgentToolError(SHUTTING_DOWN_ERROR);
        }
        if (wait == StateChangeSignal::WaitResult::TIMED_OUT){
            break;
        }
        since = changes.changes();
        after = open_program_status(backend);
    }
    bool changed = open_program_changed(before, after);
    if (!changed){
        //  The latest stats, and a change right at the timeout.
        after = open_program_status(backend);
        changed = open_program_changed(before, after);
    }

    json result = program_status_json(after);
    result["changed"] = changed;
    result["timeout_s"] = timeout_s;
    if (requested > MAX_WAIT_S){
        result["clamped_from"] = requested;
    }
    if (!changed){
        result["note"] = "the state didn't change within the timeout; call wait_for_program again to keep waiting";
    }
    return McpToolResult::json_object(std::move(result));
}


McpToolResult tool_get_options(AgentBackend& backend, const json&){
    AgentProgramOptions options = backend.get_options();
    return McpToolResult::json_object({
        {"identifier", options.identifier},
        {"options", to_nlohmann(options.options)},
    });
}

McpToolResult tool_set_options(AgentBackend& backend, const json& arguments){
    const json& changes = arguments["options"];

    //  Checked against the rules for agents of the program they are for
    //  (AgentServer_OptionRules.h); the backend refuses them if another
    //  program is open by the time they would be made.
    const std::string identifier = open_program_status(backend).identifier;
    std::vector<std::string> problems;
    for (auto iter = changes.begin(); iter != changes.end(); ++iter){
        std::string problem = agent_option_problem(identifier, iter.key(), iter.value());
        if (!problem.empty()){
            problems.emplace_back(std::move(problem));
        }
    }
    if (!problems.empty()){
        throw rejected_options_error(problems);
    }

    AgentProgramOptions now = backend.set_options(identifier, from_nlohmann(changes).to_object_throw());

    //  The named options as they are now.
    json all = to_nlohmann(now.options);
    json changed = json::object();
    for (auto iter = changes.begin(); iter != changes.end(); ++iter){
        changed[iter.key()] = all[iter.key()];
    }
    return McpToolResult::json_object({
        {"identifier", now.identifier},
        {"options", std::move(changed)},
    });
}


//  The one tool that names a game: static data from PA's Legends Z-A location
//  database, so it needs no backend.
McpToolResult tool_list_locations(AgentBackend&, const json&){
    json locations = json::array();
    for (const NintendoSwitch::PokemonLZA::TravelSpotName& location : NintendoSwitch::PokemonLZA::travel_spot_names()){
        locations.push_back({
            {"slug", location.slug},
            {"display_name", location.display_name},
        });
    }
    return McpToolResult::json_object({
        {"locations", std::move(locations)},
    });
}


McpToolResult tool_read_box_catalogue(AgentBackend& backend, const json& arguments){
    const std::string basename = arguments["basename"].get<std::string>();
    const std::string file_name = box_catalogue_file_name(basename);
    std::optional<std::string> text = backend.read_output_file(file_name);
    if (!text){
        throw AgentToolError(
            "there is no Box Sorter catalogue \"" + basename + "\" (" + file_name + ") in SerialPrograms' output folder. "
            "Write one with a Box Sorter dry run: " + box_sorter_dry_run_steps(basename) +
            "; then call read_box_catalogue again"
        );
    }
    return McpToolResult::json_object(box_catalogue_result(file_name, *text));
}


const std::map<std::string, ToolFunction>& tool_table(){
    static const std::map<std::string, ToolFunction> table{
        {"list_programs", tool_list_programs},
        {"open_program", tool_open_program},
        {"program_status", tool_program_status},
        {"start_program", tool_start_program},
        {"stop_program", tool_stop_program},
        {"wait_for_program", tool_wait_for_program},
        {"get_options", tool_get_options},
        {"set_options", tool_set_options},
        {"list_locations", tool_list_locations},
        {"switch_status", tool_switch_status},
        {"screenshot", tool_screenshot},
        {"wait_and_observe", tool_wait_and_observe},
        {"read_text", tool_read_text},
        {"press_buttons", tool_press_buttons},
        {"move_stick", tool_move_stick},
        {"run_inputs", tool_run_inputs},
        {"cancel_all_commands_blocking", tool_cancel_all_commands_blocking},
        {"get_logs", tool_get_logs},
        {"read_box_catalogue", tool_read_box_catalogue},
    };
    return table;
}

}



AgentTools::AgentTools(AgentBackend& backend)
    : m_backend(backend)
{}

McpToolResult AgentTools::call_tool(const std::string& name, const json& arguments){
    const std::map<std::string, ToolFunction>& table = tool_table();
    auto iter = table.find(name);
    if (iter == table.end()){
        return McpToolResult::error("The tool \"" + name + "\" is not implemented in this version of SerialPrograms.");
    }
    try{
        return iter->second(m_backend, arguments);
    }catch (const AgentToolError& e){
        return McpToolResult::error(e.what());
    }
}

std::vector<std::string> AgentTools::implemented_tools(){
    std::vector<std::string> ret;
    for (const auto& item : tool_table()){
        ret.emplace_back(item.first);
    }
    return ret;
}



}
}
