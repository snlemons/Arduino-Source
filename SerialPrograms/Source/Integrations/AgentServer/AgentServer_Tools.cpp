/*  Agent Server: Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include "AgentServer_Backend.h"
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

AgentProgramStatus open_program_status(const AgentBackend& backend){
    std::optional<AgentProgramStatus> status = backend.program_status();
    if (!status){
        throw AgentToolError("no program is open; open one with open_program");
    }
    return std::move(*status);
}

McpToolResult program_status_result(const AgentProgramStatus& status){
    return McpToolResult::json_object({
        {"identifier", status.identifier},
        {"state", program_state_name(status.state)},
        {"stats", status.stats},
        {"last_state_change", utc_time_string(status.last_state_change)},
    });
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


const std::map<std::string, ToolFunction>& tool_table(){
    static const std::map<std::string, ToolFunction> table{
        {"list_programs", tool_list_programs},
        {"open_program", tool_open_program},
        {"program_status", tool_program_status},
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
