/*  Agent Server: Service
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <chrono>
#include "Common/Cpp/Color.h"
#include "Common/Cpp/Time.h"
#include "Common/Cpp/HttpServer/HttpServer.h"
#include "Common/Cpp/Logging/AbstractLogger.h"
#include "AgentServer_Backend.h"
#include "AgentServer_Service.h"

namespace PokemonAutomation{
namespace AgentServer{



const AgentToolDefinitions& app_tool_definitions(){
    static const AgentToolDefinitions definitions(agent_tools_json_text(), "app");
    return definitions;
}



namespace{

//  How long start() waits for the HTTP server to report its listen result.
const std::chrono::seconds LISTEN_TIMEOUT(10);

//  Connections served at once. MCP clients use a few at a time (e.g. a GET
//  stream next to POSTs, or concurrent tool calls); more are refused.
const size_t MAX_CONNECTIONS = 8;

//  "YYYY-MM-DD HH:MM:SS.uuuuuu" -> "YYYY-MM-DD HH:MM:SS"
std::string now_text(){
    return current_time_to_str().substr(0, 19);
}

//  The socket backends bind IPv4 addresses only.
bool is_ipv4_address(const std::string& text){
    size_t parts = 0;
    size_t pos = 0;
    while (true){
        size_t end = text.find('.', pos);
        std::string part = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        if (part.empty() || part.size() > 3){
            return false;
        }
        for (char ch : part){
            if (ch < '0' || ch > '9'){
                return false;
            }
        }
        if (std::stoi(part) > 255){
            return false;
        }
        parts++;
        if (end == std::string::npos){
            break;
        }
        pos = end + 1;
    }
    return parts == 4;
}

}



AgentService::AgentService(Logger& logger, ThreadPool& thread_pool, AgentBackend& backend)
    : m_logger(logger)
    , m_thread_pool(thread_pool)
    , m_backend(backend)
    , m_tools(backend)
{}
AgentService::~AgentService(){
    stop();
}

void AgentService::add_listener(Listener& listener){
    m_listeners.add(listener);
}
void AgentService::remove_listener(Listener& listener){
    m_listeners.remove(listener);
}
void AgentService::report_status_changed(){
    m_listeners.run_method(&Listener::on_agent_status_changed);
}

AgentServiceStatus AgentService::status() const{
    std::lock_guard<Mutex> lg(m_status_lock);
    return m_status;
}


std::string AgentService::start(const AgentServiceConfig& config){
    std::string error;
    {
        std::lock_guard<Mutex> lg(m_lifetime_lock);
        stop_locked();

        std::string address = config.bind_address == "localhost" ? "127.0.0.1" : config.bind_address;
        std::unique_ptr<McpServer> mcp;
        if (config.mcp.access_token.empty()){
            error = "Set an access token first. Agents must send it to connect.";
        }else if (!is_ipv4_address(address)){
            error = "Invalid bind address \"" + config.bind_address + "\". Use an IPv4 address such as 127.0.0.1.";
        }else{
            try{
                mcp = std::make_unique<McpServer>(
                    m_logger, app_tool_definitions(), m_tools, config.mcp,
                    static_cast<McpServerObserver*>(this)
                );
            }catch (const std::exception& e){
                error = std::string("Unable to load the tool definitions: ") + e.what();
            }
        }

        std::unique_ptr<HttpServer> http;
        if (mcp){
            m_backend.program_state_changes().set_cancelled(false);
            {
                std::lock_guard<Mutex> llg(m_listen_lock);
                m_listen_finished = false;
                m_listen_error.clear();
            }
            http = std::make_unique<HttpServer>(m_thread_pool, MAX_CONNECTIONS);
            http->add_listener(static_cast<AbstractHttpServer::Listener&>(*this));
            McpServer* mcp_ptr = mcp.get();
            http->start(
                address, config.port,
                [mcp_ptr](const AbstractHttpServer::Request& request, AbstractHttpServer::Response& response, AbstractHttpServer::HandlerContext&){
                    mcp_ptr->handle(request, response);
                }
            );
            std::unique_lock<Mutex> llg(m_listen_lock);
            bool finished = m_listen_cv.wait_for(llg, LISTEN_TIMEOUT, [this]{
                return m_listen_finished;
            });
            if (!finished){
                error = "Timed out starting the server.";
            }else if (!m_listen_error.empty()){
                error = "Unable to listen on " + address + ", port " + std::to_string(config.port) + ": " + m_listen_error;
            }
        }

        AgentServiceStatus status;
        if (error.empty()){
            m_logger.log("[AgentServer] Listening on " + address + ", port " + std::to_string(config.port), COLOR_BLUE);
            status.listening = true;
            status.bind_address = address;
            status.port = config.port;
            m_mcp = std::move(mcp);
            m_http = std::move(http);
        }else{
            m_logger.log("[AgentServer] Not started: " + error, COLOR_RED);
            if (http){
                shut_down(*http);
            }
            status.error = error;
        }
        reset_status(std::move(status));
    }
    report_status_changed();
    return error;
}

void AgentService::stop(){
    {
        std::lock_guard<Mutex> lg(m_lifetime_lock);
        if (!m_http){
            return;
        }
        stop_locked();
        m_logger.log("[AgentServer] Stopped.", COLOR_BLUE);
        reset_status(AgentServiceStatus());
    }
    report_status_changed();
}

void AgentService::stop_locked(){
    if (m_http){
        //  Waits for the requests in flight, which may still use m_mcp.
        //  wait_for_program can take minutes, so end those first.
        m_backend.program_state_changes().set_cancelled(true);
        shut_down(*m_http);
        m_http.reset();
    }
    m_mcp.reset();
}

void AgentService::shut_down(HttpServer& http){
    http.stop();
    http.remove_listener(static_cast<AbstractHttpServer::Listener&>(*this));
}

void AgentService::reset_status(AgentServiceStatus status){
    std::lock_guard<Mutex> lg(m_status_lock);
    m_status = std::move(status);
    m_session_count = 0;
}

void AgentService::expire_idle_sessions(){
    std::lock_guard<Mutex> lg(m_lifetime_lock);
    if (m_mcp){
        m_mcp->expire_idle_sessions();
    }
}



void AgentService::on_listen_finished(const std::string& error_message){
    std::lock_guard<Mutex> lg(m_listen_lock);
    m_listen_finished = true;
    m_listen_error = error_message;
    m_listen_cv.notify_all();
}
void AgentService::on_connect_rejected(){
    m_logger.log(
        "[AgentServer] Refused a connection: " + std::to_string(MAX_CONNECTIONS) + " are open already.",
        COLOR_ORANGE
    );
}


void AgentService::on_session_started(const std::string& client_name){
    std::string now = now_text();
    {
        std::lock_guard<Mutex> lg(m_status_lock);
        m_session_count++;
        m_status.agent_connected = true;
        m_status.agent_name = client_name;
        m_status.agent_last_seen = std::move(now);
    }
    report_status_changed();
}
void AgentService::on_session_ended(){
    {
        std::lock_guard<Mutex> lg(m_status_lock);
        if (m_session_count > 0){
            m_session_count--;
        }
        m_status.agent_connected = m_session_count > 0;
    }
    report_status_changed();
}
void AgentService::on_request(){
    std::string now = now_text();
    {
        std::lock_guard<Mutex> lg(m_status_lock);
        m_status.agent_last_seen = std::move(now);
    }
    report_status_changed();
}
void AgentService::on_tool_call(const std::string& tool_name){
    std::string now = now_text();
    {
        std::lock_guard<Mutex> lg(m_status_lock);
        m_status.last_action = tool_name;
        m_status.last_action_time = now;
        m_status.agent_last_seen = std::move(now);
        m_status.last_action_failed = false;
        m_status.tool_calls++;
    }
    report_status_changed();
}
void AgentService::on_tool_finished(const std::string& tool_name, bool is_error){
    if (!is_error){
        return;
    }
    {
        std::lock_guard<Mutex> lg(m_status_lock);
        if (m_status.last_action == tool_name){
            m_status.last_action_failed = true;
        }
    }
    report_status_changed();
}



}
}
