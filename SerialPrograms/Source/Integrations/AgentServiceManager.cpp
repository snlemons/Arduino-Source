/*  Agent Service Manager
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <chrono>
#include "Common/Cpp/Containers/Pimpl.tpp"
#include "CommonFramework/Globals.h"
#include "CommonFramework/GlobalServices.h"
#include "CommonFramework/GlobalSettingsPanel.h"
#include "CommonFramework/Logging/Logger.h"
#include "CommonFramework/Tools/GlobalThreadPools.h"
#include "Integrations/AgentServer/AgentServer_ProgramBackend.h"
#include "AgentServiceSettings.h"
#include "AgentServiceManager.h"

namespace PokemonAutomation{
namespace Integration{

using AgentServer::AgentServiceStatus;



namespace{

//  How often idle agent sessions are checked for, for the status line.
const std::chrono::seconds IDLE_CHECK_PERIOD(10);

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

std::string describe(const AgentServiceStatus& status){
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



AgentServiceManager& AgentServiceManager::instance(){
    static AgentServiceManager manager;
    return manager;
}

AgentServiceManager::AgentServiceManager()
    : m_settings(*GlobalSettings::instance().AGENT_SERVICE)
{}
AgentServiceManager::~AgentServiceManager(){
    stop();
}


void AgentServiceManager::start(){
    {
        std::lock_guard<Mutex> lg(m_lock);
        if (m_running){
            return;
        }
    }
    //  On the GUI thread: the program lists' descriptors are made here.
    m_backend = std::make_unique<AgentServer::ProgramBackend>();
    m_service = std::make_unique<AgentServer::AgentService>(
        global_logger_tagged(),
        GlobalThreadPools::unlimited_normal(),
        *m_backend
    );
    m_service->add_listener(*this);
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_running = true;
    }
    m_settings.add_settings_listener(*this);
    global_periodic_runner().add_runnable(*this, IDLE_CHECK_PERIOD);
    on_config_value_changed(nullptr);
}

void AgentServiceManager::stop(){
    AsyncTask task;
    {
        std::lock_guard<Mutex> lg(m_lock);
        if (!m_running){
            return;
        }
        m_running = false;
        task = std::move(m_apply_task);
    }
    m_settings.remove_settings_listener(*this);
    global_periodic_runner().remove_runnable(*this);
    //  The apply in flight finishes; pending ones are dropped (m_running).
    task.wait_and_ignore_exceptions();

    m_service->stop();
    m_service->remove_listener(*this);
    m_service.reset();
    m_backend.reset();
    m_settings.status.set_text(describe(AgentServiceStatus()));
}


void AgentServiceManager::on_config_value_changed(void*){
    AsyncTask finished;     //  destroyed after the lock is released
    std::lock_guard<Mutex> lg(m_lock);
    if (!m_running){
        return;
    }
    m_apply_pending = true;
    if (m_applying){
        return;             //  the running apply picks this change up
    }
    m_applying = true;
    finished = std::move(m_apply_task);
    m_apply_task = GlobalThreadPools::unlimited_normal().dispatch([this]{
        apply_pending_settings();
    });
}

void AgentServiceManager::apply_pending_settings(){
    while (true){
        {
            std::lock_guard<Mutex> lg(m_lock);
            if (!m_running || !m_apply_pending){
                m_applying = false;
                return;
            }
            m_apply_pending = false;
        }
        apply_settings();
    }
}

void AgentServiceManager::apply_settings(){
    //  m_service is alive: stop() waits for this task before resetting it.
    if (!m_settings.enabled()){
        m_service->stop();
        m_settings.status.set_text(describe(m_service->status()));
        return;
    }

    AgentServer::AgentServiceConfig config;
    config.bind_address = (std::string)m_settings.bind_address;
    config.port = (uint16_t)m_settings.port;
    config.mcp.access_token = (std::string)m_settings.token;
    config.mcp.allowed_hosts = m_settings.allowed_host_list();
    config.mcp.server_version = PROGRAM_VERSION;
    m_service->start(config);
}


void AgentServiceManager::on_agent_status_changed(){
    //  Only called while m_service is alive: stop() removes this listener
    //  (which waits for running callbacks) before destroying the service.
    //  The status line's widget updates itself on the GUI thread.
    m_settings.status.set_text(describe(m_service->status()));
}

void AgentServiceManager::run() noexcept{
    //  Only called while m_service is alive: stop() removes this runnable
    //  (which waits for a running call) before destroying the service.
    m_service->expire_idle_sessions();
}



}
}
