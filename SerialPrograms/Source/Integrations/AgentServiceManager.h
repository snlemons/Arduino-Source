/*  Agent Service Manager
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  Runs the app's agent service (AgentServer/AgentServer_Service.h) as the
 *  "Agent API" Global Settings say: starts it when they are enabled, restarts
 *  it when they change, stops it when they are disabled and on exit, and keeps
 *  the settings' status line up to date.
 *
 *  Threads: settings changes arrive on the GUI thread. They are applied on a
 *  thread from the app's pool, one at a time, so the GUI never waits for a
 *  tool call in flight when the service restarts. Applying creates no Qt
 *  objects: the service is Qt-free, and the status line is a StaticTextOption,
 *  whose widget picks up changes on the GUI thread itself.
 */

#ifndef PokemonAutomation_AgentServiceManager_H
#define PokemonAutomation_AgentServiceManager_H

#include <memory>
#include "Common/Cpp/Concurrency/AsyncTask.h"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Concurrency/PeriodicRunner.h"
#include "Common/Cpp/Options/ConfigOption.h"
#include "Integrations/AgentServer/AgentServer_Service.h"

namespace PokemonAutomation{
namespace AgentServer{
    class ProgramBackend;
}
namespace Integration{

class AgentServiceSettingsOption;


class AgentServiceManager
    : private ConfigOption::Listener
    , private AgentServer::AgentService::Listener
    , private PeriodicRunner::Runnable
{
public:
    static AgentServiceManager& instance();

    //  Call once on the GUI thread, after the settings are loaded. Starts the
    //  service if it is enabled, and follows the settings from then on.
    void start();

    //  Call on exit. Stops following the settings and stops the service,
    //  waiting for the tool call in flight.
    void stop();

private:
    AgentServiceManager();
    ~AgentServiceManager();

    //  ConfigOption::Listener: a setting changed. Schedules an apply.
    virtual void on_config_value_changed(void* object) override;

    //  AgentService::Listener
    virtual void on_agent_status_changed() override;

    //  PeriodicRunner::Runnable: ends idle agent sessions, so the status line
    //  stops showing an agent that went away.
    virtual void run() noexcept override;

    //  Runs on the pool: applies the settings until no change is pending.
    void apply_pending_settings();
    void apply_settings();

private:
    AgentServiceSettingsOption& m_settings;

    //  Guards m_running, m_apply_pending, m_applying and m_apply_task.
    Mutex m_lock;
    bool m_running = false;
    bool m_apply_pending = false;
    bool m_applying = false;
    AsyncTask m_apply_task;

    //  Set in start() and cleared in stop(), on the GUI thread, while no
    //  apply is running.
    std::unique_ptr<AgentServer::ProgramBackend> m_backend;
    std::unique_ptr<AgentServer::AgentService> m_service;
};



}
}
#endif
