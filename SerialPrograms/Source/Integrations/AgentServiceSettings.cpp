/*  Agent Service Settings
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include "Integrations/AgentServer/AgentServer_Defaults.h"
#include "Integrations/AgentServer/AgentServer_RandomHex.h"
#include "AgentServiceSettings.h"

namespace PokemonAutomation{
namespace Integration{



AgentServiceSettingsOption::~AgentServiceSettingsOption(){
    generate_token.remove_listener(static_cast<ButtonListener&>(*this));
}
AgentServiceSettingsOption::AgentServiceSettingsOption()
    : GroupOption(
        "Agent API (MCP)",
        LockMode::UNLOCK_WHILE_RUNNING,
        GroupOption::EnableMode::DEFAULT_DISABLED,
        false,
        false
    )
    , status("<b>Status:</b> Off.")
    , bind_address(
        false,
        "<b>Bind Address:</b><br>The IPv4 address to listen on (or \"localhost\"). "
        "127.0.0.1 accepts only this computer. "
        "0.0.0.0 accepts every network, e.g. for an agent in a container: only use it with a firewall.",
        LockMode::UNLOCK_WHILE_RUNNING,
        AgentServer::DEFAULT_BIND_ADDRESS, AgentServer::DEFAULT_BIND_ADDRESS
    )
    , port(
        "<b>Port:</b>",
        LockMode::UNLOCK_WHILE_RUNNING,
        AgentServer::DEFAULT_PORT, 1, 65535
    )
    , token(
        false,
        "<b>Access Token:</b><br>Agents must send \"Authorization: Bearer &lt;token&gt;\". "
        "Anyone with this token can control your console, so keep it secret. Required.",
        LockMode::UNLOCK_WHILE_RUNNING,
        "", "Press \"Generate Token\" or enter a long random string."
    )
    , generate_token("", "Generate Token")
    , allowed_hosts(
        false,
        "<b>Allowed Host Names:</b><br>Comma-separated names the agent may use to reach this computer, "
        "besides localhost, 127.0.0.1 and [::1]. E.g. a container's name for the host. "
        "Requests for any other Host are refused (protection against DNS rebinding).",
        LockMode::UNLOCK_WHILE_RUNNING,
        "", "host.docker.internal"
    )
{
    PA_ADD_STATIC(status);
    PA_ADD_OPTION(bind_address);
    PA_ADD_OPTION(port);
    PA_ADD_OPTION(token);
    PA_ADD_OPTION(generate_token);
    PA_ADD_OPTION(allowed_hosts);

    generate_token.add_listener(static_cast<ButtonListener&>(*this));
}

void AgentServiceSettingsOption::add_settings_listener(ConfigOption::Listener& listener){
    this->add_listener(listener);
    bind_address.add_listener(listener);
    port.add_listener(listener);
    token.add_listener(listener);
    allowed_hosts.add_listener(listener);
}
void AgentServiceSettingsOption::remove_settings_listener(ConfigOption::Listener& listener){
    allowed_hosts.remove_listener(listener);
    token.remove_listener(listener);
    port.remove_listener(listener);
    bind_address.remove_listener(listener);
    this->remove_listener(listener);
}

std::vector<std::string> AgentServiceSettingsOption::allowed_host_list() const{
    std::vector<std::string> ret;
    std::string current;
    for (char ch : (std::string)allowed_hosts){
        if (ch == ',' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'){
            if (!current.empty()){
                ret.emplace_back(std::move(current));
                current.clear();
            }
            continue;
        }
        current += ch;
    }
    if (!current.empty()){
        ret.emplace_back(std::move(current));
    }
    return ret;
}

void AgentServiceSettingsOption::on_press(ButtonCell& button){
    if (&button == &generate_token){
        token.set(AgentServer::random_hex(24));
    }
}



}
}
