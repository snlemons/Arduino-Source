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
#include "ControllerInput/ControllerInput.h"
#include "Integrations/AgentServer/AgentServer_ProgramBackend.h"
#include "AgentServiceSettings.h"
#include "AgentServiceStatusText.h"
#include "AgentServiceManager.h"

namespace PokemonAutomation{
namespace Integration{

using AgentServer::AgentServiceStatus;



namespace{

//  How often idle agent sessions are checked for, for the status line.
const std::chrono::seconds IDLE_CHECK_PERIOD(10);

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
    //  The user's keyboard and gamepad input ends the agent's direct inputs.
    //  An observer, not a listener: it must not enable the controller input
    //  (the gamepad's release gate counts the listeners).
    global_input_add_observer(m_backend->user_input_observer());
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
    global_input_remove_observer(m_backend->user_input_observer());
    m_backend.reset();
    m_settings.status.set_text(agent_status_html(AgentServiceStatus()));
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
        m_settings.status.set_text(agent_status_html(m_service->status()));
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
    m_settings.status.set_text(agent_status_html(m_service->status()));
}

void AgentServiceManager::run() noexcept{
    //  Only called while m_service is alive: stop() removes this runnable
    //  (which waits for a running call) before destroying the service.
    m_service->expire_idle_sessions();
}



}
}
