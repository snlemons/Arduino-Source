/*  Agent Server: Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The app's implementation of the tools in AgentTools.json: each tool turns
 *  its (already validated) arguments into calls on an AgentBackend and the
 *  answer into a tool result.
 *
 *  Adding a tool:
 *  1.  Add it to AgentTools.json with "hosts": ["app"] and its inputSchema.
 *  2.  Add what it needs to AgentBackend (and both backends).
 *  3.  Add a function to the table in AgentServer_Tools.cpp.
 *  4.  Add a test to AgentServer_Tests.cpp that calls it through MCP.
 *  The tests check that steps 1 and 3 name the same tools.
 */

#ifndef PokemonAutomation_AgentServer_Tools_H
#define PokemonAutomation_AgentServer_Tools_H

#include <string>
#include <vector>
#include "AgentServer_McpServer.h"

namespace PokemonAutomation{
namespace AgentServer{

class AgentBackend;


class AgentTools : public McpToolHandler{
public:
    explicit AgentTools(AgentBackend& backend);

    virtual McpToolResult call_tool(const std::string& name, const nlohmann::json& arguments) override;

    //  The names of all the tools implemented here, sorted.
    static std::vector<std::string> implemented_tools();

private:
    AgentBackend& m_backend;
};



}
}
#endif
