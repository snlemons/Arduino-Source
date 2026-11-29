/*  Agent Server: Service
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The Agent API as one object: an MCP server (AgentServer_McpServer.h) on
 *  upstream's Qt-free HTTP server (Common/Cpp/HttpServer), serving the tools in
 *  AgentTools.json (AgentServer_Tools.h) on top of an AgentBackend. It also
 *  keeps the status the GUI shows: listening or not, whether an agent is
 *  connected, when it was last seen, and its last action.
 *
 *  This class has no settings and no GUI, so the tests run it with a fake
 *  backend. In the app, AgentServiceManager (Integrations/AgentServiceManager.h)
 *  owns one, with the production backend, and starts and stops it from the
 *  Global Settings.
 */

#ifndef PokemonAutomation_AgentServer_Service_H
#define PokemonAutomation_AgentServer_Service_H

#include <stdint.h>
#include <memory>
#include <string>
#include "Common/Cpp/ListenerSet.h"
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/HttpServer/AbstractHttpServer.h"
#include "AgentServer_Defaults.h"
#include "AgentServer_McpServer.h"
#include "AgentServer_Tools.h"

namespace PokemonAutomation{
    class Logger;
    class ThreadPool;
    class HttpServer;
namespace AgentServer{

class AgentBackend;


//  The tools the app serves: AgentTools.json, tools with host "app".
//  Throws if the embedded file is malformed (caught by the tests).
const AgentToolDefinitions& app_tool_definitions();


struct AgentServiceConfig{
    //  An IPv4 address ("127.0.0.1", "0.0.0.0", ...) or "localhost".
    std::string bind_address = DEFAULT_BIND_ADDRESS;
    uint16_t port = DEFAULT_PORT;
    McpServerConfig mcp;        //  the access token is required
};


struct AgentServiceStatus{
    bool listening = false;
    std::string bind_address;
    uint16_t port = 0;
    std::string error;              //  why the last start failed; empty if it didn't

    bool agent_connected = false;   //  an MCP session is open (and not idle too long)
    std::string agent_name;         //  the client that started the latest session
    std::string agent_last_seen;    //  local time of the agent's latest request
    std::string last_action;        //  the latest tool call's name, e.g. "list_programs"
    std::string last_action_time;   //  local time of the latest tool call
    bool last_action_failed = false;
    uint64_t tool_calls = 0;        //  since the service started
};


class AgentService : private McpServerObserver, private AbstractHttpServer::Listener{
public:
    //  Called on whichever thread changed the status (HTTP handler threads or
    //  the caller of start(), stop() or expire_idle_sessions()). Must return
    //  quickly, and may call status() but nothing else on this class.
    struct Listener{
        virtual void on_agent_status_changed() = 0;
    };

public:
    AgentService(Logger& logger, ThreadPool& thread_pool, AgentBackend& backend);
    ~AgentService();

    //  Start listening with `config`, restarting if already running.
    //  Returns an empty string on success, otherwise the error, which is also
    //  kept in the status. A start without an access token is refused.
    std::string start(const AgentServiceConfig& config);

    //  Stop listening. Ends the wait_for_program calls in flight, and waits
    //  for the other tool calls in flight to return.
    void stop();

    //  End idle MCP sessions now, so the status stops showing an agent that
    //  went away without saying so. Requests do this too.
    void expire_idle_sessions();

    AgentServiceStatus status() const;

    void add_listener(Listener& listener);
    void remove_listener(Listener& listener);

private:
    void stop_locked();
    //  Stop `http` (waiting for its requests in flight) and stop listening to it.
    void shut_down(HttpServer& http);
    //  Replace the status, e.g. on start or stop; no session is open then.
    void reset_status(AgentServiceStatus status);
    void report_status_changed();

    //  McpServerObserver
    virtual void on_session_started(const std::string& client_name) override;
    virtual void on_session_ended() override;
    virtual void on_request() override;
    virtual void on_tool_call(const std::string& tool_name) override;
    virtual void on_tool_finished(const std::string& tool_name, bool is_error) override;

    //  AbstractHttpServer::Listener
    virtual void on_listen_finished(const std::string& error_message) override;
    virtual void on_connect_rejected() override;

private:
    Logger& m_logger;
    ThreadPool& m_thread_pool;
    AgentBackend& m_backend;
    AgentTools m_tools;

    //  Serializes start(), stop() and expire_idle_sessions().
    Mutex m_lifetime_lock;
    std::unique_ptr<McpServer> m_mcp;
    std::unique_ptr<HttpServer> m_http;

    //  The result of the HTTP server's latest start, from on_listen_finished().
    Mutex m_listen_lock;
    ConditionVariable m_listen_cv;
    bool m_listen_finished = false;
    std::string m_listen_error;

    //  Guards m_status and m_session_count. Never held while calling into the
    //  MCP or HTTP server, or the listeners.
    mutable Mutex m_status_lock;
    AgentServiceStatus m_status;
    size_t m_session_count = 0;

    ListenerSet<Listener> m_listeners;
};



}
}
#endif
