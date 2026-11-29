/*  Agent Server: MCP Server
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The Model Context Protocol (MCP) over "Streamable HTTP", served at POST /mcp.
 *  Any MCP client (Claude Code, Codex, Hermes, ...) can connect to it and call
 *  the tools in AgentTools.json. This class does the protocol; the tools
 *  themselves are implemented by a `McpToolHandler` (see AgentServer_Tools.h).
 *  It plugs into any AbstractHttpServer (Common/Cpp/HttpServer) as its handler.
 *
 *  Protocol support:
 *  - The initialize handshake, protocol versions 2024-11-05 through 2025-11-25.
 *    Newer clients first probe `server/discover` (protocol 2026-07-28); that gets
 *    "method not found", which tells them to fall back to the handshake.
 *  - Requests: initialize, ping, tools/list, tools/call. Notifications are accepted
 *    and ignored. Responses are plain JSON (no server-sent-event streams).
 *  - GET /mcp (a server-to-client event stream) is not offered: 405.
 *  - DELETE /mcp ends the session. Sessions idle for longer than
 *    `McpServerConfig::session_idle_timeout` end on their own.
 *
 *  Security (the server can press any button on the user's console):
 *  - Bearer token: every request needs "Authorization: Bearer <token>". An
 *    empty `McpServerConfig::access_token` rejects every request.
 *  - DNS-rebinding protection: requests from web pages (with an Origin header) are
 *    rejected unless the origin is this machine, and the Host header must be
 *    present and name this machine or one of `McpServerConfig::allowed_hosts`.
 *  - Every tool call is logged with its name and arguments. The token is only
 *    ever in a header, so it never reaches the log.
 *
 *  From upstream draft PR #1519, moved onto AbstractHttpServer.
 */

#ifndef PokemonAutomation_AgentServer_McpServer_H
#define PokemonAutomation_AgentServer_McpServer_H

#include <stdint.h>
#include <chrono>
#include <map>
#include <string>
#include <vector>
#include "3rdParty-Core/nlohmann/json.hpp"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/HttpServer/AbstractHttpServer.h"
#include "AgentServer_ToolDefinitions.h"

namespace PokemonAutomation{
    class Logger;
namespace AgentServer{


//  One content block of a tool result.
struct McpContent{
    enum class Type{ TEXT, IMAGE };
    Type type = Type::TEXT;
    std::string text;               //  TEXT
    std::string base64_data;        //  IMAGE
    std::string mime_type;          //  IMAGE, e.g. "image/jpeg"

    static McpContent make_text(std::string text);
    static McpContent make_image(std::string base64_data, std::string mime_type);
};

//  What a tool returns. `is_error` marks a failure the agent should see and react
//  to (bad arguments, no program open, the program is running, ...).
struct McpToolResult{
    std::vector<McpContent> content;
    bool is_error = false;

    //  If not null, sent as "structuredContent" (an object), next to a text block
    //  holding the same JSON for clients that only read text.
    nlohmann::json structured;

    static McpToolResult text(std::string message);
    static McpToolResult error(std::string message);
    static McpToolResult json_object(nlohmann::json object);
};


//  Implements the tools. `call_tool()` runs on an HTTP handler thread and may
//  block while the tool runs. It is only called for tools in the definitions,
//  with arguments that passed schema validation and have top-level defaults
//  filled in. Exceptions are caught and reported to the agent as tool errors.
class McpToolHandler{
public:
    virtual ~McpToolHandler() = default;
    virtual McpToolResult call_tool(const std::string& name, const nlohmann::json& arguments) = 0;
};


//  Told about agent activity, e.g. to show it in the GUI. Called on HTTP handler
//  threads (or the caller of `expire_idle_sessions()`), possibly concurrently.
//  Must return quickly and must not throw.
class McpServerObserver{
public:
    virtual ~McpServerObserver() = default;
    virtual void on_session_started(const std::string& /*client_name*/){}
    //  A session ended: the client sent DELETE, it was idle for too long, or it
    //  was the oldest of too many.
    virtual void on_session_ended(){}
    //  An authorized request arrived (any method).
    virtual void on_request(){}
    virtual void on_tool_call(const std::string& /*tool_name*/, const nlohmann::json& /*arguments*/){}
    virtual void on_tool_finished(const std::string& /*tool_name*/, bool /*is_error*/){}
};


//  How long a session may go without a request before it ends.
inline constexpr std::chrono::milliseconds DEFAULT_SESSION_IDLE_TIMEOUT = std::chrono::minutes(10);

struct McpServerConfig{
    std::string server_version;     //  reported to clients, e.g. the app version
    std::string access_token;       //  required; empty = reject every request

    //  Host names (without port) accepted in the Host header besides this
    //  machine's ("localhost", "127.0.0.1", "[::1]"), e.g. a container's alias
    //  for the host. Compared case-insensitively.
    std::vector<std::string> allowed_hosts;

    std::chrono::milliseconds session_idle_timeout = DEFAULT_SESSION_IDLE_TIMEOUT;
};


class McpServer{
public:
    McpServer(
        Logger& logger,
        const AgentToolDefinitions& definitions,
        McpToolHandler& handler,
        McpServerConfig config,
        McpServerObserver* observer = nullptr
    );

    //  Handle one HTTP request. Thread-safe; use as the AbstractHttpServer handler.
    void handle(const AbstractHttpServer::Request& request, AbstractHttpServer::Response& response);

    //  End the sessions that have been idle for longer than the timeout.
    //  Requests do this too; call it to notice idle agents without traffic.
    void expire_idle_sessions();

    //  Protocol versions accepted in initialize, newest first.
    static const std::vector<std::string>& supported_protocol_versions();

    size_t active_sessions() const;

private:
    using Clock = std::chrono::steady_clock;
    struct Session{
        uint64_t serial;            //  creation order
        Clock::time_point last_seen;
    };

    //  Fills `response` and returns false if the request is not allowed.
    bool check_access(const AbstractHttpServer::Request& request, AbstractHttpServer::Response& response) const;
    bool is_allowed_host(const std::string& host) const;

    //  Handle one JSON-RPC message. Returns the response, or null for a
    //  notification or response (which get no reply).
    nlohmann::json handle_message(const nlohmann::json& message, std::string& new_session_id);

    nlohmann::json handle_initialize(const nlohmann::json& params, std::string& new_session_id);
    nlohmann::json handle_tools_call(const nlohmann::json& params);

    void report_sessions_ended(size_t count);

private:
    Logger& m_logger;
    const AgentToolDefinitions& m_definitions;
    McpToolHandler& m_handler;
    const McpServerConfig m_config;
    McpServerObserver* m_observer;

    mutable Mutex m_lock;
    std::map<std::string, Session> m_sessions;     //  by session ID
    uint64_t m_session_counter = 0;
};



}
}
#endif
