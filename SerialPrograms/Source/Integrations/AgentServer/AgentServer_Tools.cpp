/*  Agent Server: Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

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


const std::map<std::string, ToolFunction>& tool_table(){
    static const std::map<std::string, ToolFunction> table{
        {"list_programs", tool_list_programs},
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
