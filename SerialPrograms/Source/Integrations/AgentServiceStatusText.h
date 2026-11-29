/*  Agent Service Status Text
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The status line of the "Agent API (MCP)" Global Settings group
 *  (AgentServiceSettingsOption::status), as rich text.
 */

#ifndef PokemonAutomation_AgentServiceStatusText_H
#define PokemonAutomation_AgentServiceStatusText_H

#include <string>
#include "Integrations/AgentServer/AgentServer_Service.h"

namespace PokemonAutomation{
namespace Integration{


//  E.g. "Status: Listening at http://127.0.0.1:8765/mcp, Agent connected: ...".
//  Agent-supplied text (its client name) is HTML-escaped.
std::string agent_status_html(const AgentServer::AgentServiceStatus& status);


}
}
#endif
