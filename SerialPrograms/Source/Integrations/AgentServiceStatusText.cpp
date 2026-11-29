/*  Agent Service Status Text
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "AgentServiceStatusText.h"

namespace PokemonAutomation{
namespace Integration{

using AgentServer::AgentServiceStatus;



namespace{

//  Agent-supplied text (e.g. its client name) is shown in a rich-text label.
std::string escape_html(const std::string& text){
    std::string ret;
    for (char ch : text){
        switch (ch){
        case '<':
            ret += "&lt;";
            break;
        case '>':
            ret += "&gt;";
            break;
        case '&':
            ret += "&amp;";
            break;
        case '"':
            ret += "&quot;";
            break;
        default:
            ret += ch;
        }
    }
    return ret;
}

}



std::string agent_status_html(const AgentServiceStatus& status){
    std::string text = "<b>Status:</b> ";
    if (!status.error.empty()){
        return text + "<font color=\"red\">Not running: " + escape_html(status.error) + "</font>";
    }
    if (!status.listening){
        return text + "Off.";
    }

    text += "Listening at http://" + escape_html(status.bind_address) + ":" + std::to_string(status.port) + "/mcp<br>";
    if (status.agent_connected){
        text += "<font color=\"blue\"><b>Agent connected:</b> " + escape_html(status.agent_name) + "</font>";
    }else{
        text += "No agent connected.";
    }
    if (!status.agent_last_seen.empty()){
        text += " Last seen at " + escape_html(status.agent_last_seen) + ".";
    }
    text += "<br>";
    if (status.last_action.empty()){
        text += "Last action: none";
    }else{
        text += "Last action: " + escape_html(status.last_action) + " at " + escape_html(status.last_action_time);
        if (status.last_action_failed){
            text += " <font color=\"red\">(failed)</font>";
        }
        text += " (" + std::to_string(status.tool_calls) + " tool call(s) so far)";
    }
    return text;
}



}
}
