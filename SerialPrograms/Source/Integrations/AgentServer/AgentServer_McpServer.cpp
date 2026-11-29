/*  Agent Server: MCP Server
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <cctype>
#include "Common/Cpp/Color.h"
#include "Common/Cpp/Logging/AbstractLogger.h"
#include "AgentServer_RandomHex.h"
#include "AgentServer_McpServer.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;
using Request = AbstractHttpServer::Request;
using Response = AbstractHttpServer::Response;



McpContent McpContent::make_text(std::string text){
    McpContent ret;
    ret.type = Type::TEXT;
    ret.text = std::move(text);
    return ret;
}
McpContent McpContent::make_image(std::string base64_data, std::string mime_type){
    McpContent ret;
    ret.type = Type::IMAGE;
    ret.base64_data = std::move(base64_data);
    ret.mime_type = std::move(mime_type);
    return ret;
}
McpToolResult McpToolResult::text(std::string message){
    McpToolResult ret;
    ret.content.emplace_back(McpContent::make_text(std::move(message)));
    return ret;
}
McpToolResult McpToolResult::error(std::string message){
    McpToolResult ret = text(std::move(message));
    ret.is_error = true;
    return ret;
}
McpToolResult McpToolResult::json_object(json object){
    McpToolResult ret = text(object.dump());
    ret.structured = std::move(object);
    return ret;
}



namespace{

//  JSON-RPC 2.0 error codes.
const int PARSE_ERROR       = -32700;
const int INVALID_REQUEST   = -32600;
const int METHOD_NOT_FOUND  = -32601;
const int INVALID_PARAMS    = -32602;
const int INTERNAL_ERROR    = -32603;

//  Longest argument text written to the log for one tool call.
const size_t MAX_LOGGED_ARGUMENT_CHARS = 2000;

//  Clients that vanish never send DELETE; beyond this many sessions the
//  oldest ones end.
const size_t MAX_SESSIONS = 64;


json rpc_error(const json& id, int code, const std::string& message){
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    };
}
json rpc_result(const json& id, json result){
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", std::move(result)},
    };
}

void set_text(Response& response, int status, std::string body){
    response.status = status;
    response.headers.emplace_back("Content-Type", "text/plain; charset=utf-8");
    response.body = std::move(body);
}
void set_json(Response& response, int status, const json& body){
    response.status = status;
    response.headers.emplace_back("Content-Type", "application/json");
    response.body = body.dump();
}

std::string to_lower(std::string text){
    for (char& ch : text){
        ch = (char)std::tolower((unsigned char)ch);
    }
    return text;
}

//  "localhost:8765" -> "localhost", "[::1]:8765" -> "[::1]", "127.0.0.1" -> "127.0.0.1"
std::string host_without_port(const std::string& host){
    if (host.starts_with("[")){
        size_t end = host.find(']');
        return end == std::string::npos ? host : host.substr(0, end + 1);
    }
    size_t colon = host.find(':');
    return colon == std::string::npos ? host : host.substr(0, colon);
}
bool is_local_host_name(const std::string& host){
    std::string name = to_lower(host_without_port(host));
    return name == "localhost" || name == "127.0.0.1" || name == "[::1]";
}

//  Compare without an early exit, so response timing doesn't reveal the token.
bool constant_time_equals(const std::string& a, const std::string& b){
    if (a.size() != b.size()){
        return false;
    }
    unsigned char diff = 0;
    for (size_t c = 0; c < a.size(); c++){
        diff |= (unsigned char)(a[c] ^ b[c]);
    }
    return diff == 0;
}

std::string arguments_for_log(const json& arguments){
    std::string text = arguments.dump();
    if (text.size() > MAX_LOGGED_ARGUMENT_CHARS){
        text = text.substr(0, MAX_LOGGED_ARGUMENT_CHARS) + "... (" + std::to_string(text.size()) + " chars)";
    }
    return text;
}

json to_json(const McpToolResult& result){
    json content = json::array();
    for (const McpContent& block : result.content){
        if (block.type == McpContent::Type::IMAGE){
            content.push_back({
                {"type", "image"},
                {"data", block.base64_data},
                {"mimeType", block.mime_type},
            });
        }else{
            content.push_back({
                {"type", "text"},
                {"text", block.text},
            });
        }
    }
    json ret = {
        {"content", std::move(content)},
        {"isError", result.is_error},
    };
    if (result.structured.is_object()){
        ret["structuredContent"] = result.structured;
    }
    return ret;
}

}



const std::vector<std::string>& McpServer::supported_protocol_versions(){
    static const std::vector<std::string> versions{
        "2025-11-25",
        "2025-06-18",
        "2025-03-26",
        "2024-11-05",
    };
    return versions;
}


McpServer::McpServer(
    Logger& logger,
    const AgentToolDefinitions& definitions,
    McpToolHandler& handler,
    McpServerConfig config,
    McpServerObserver* observer
)
    : m_logger(logger)
    , m_definitions(definitions)
    , m_handler(handler)
    , m_config(std::move(config))
    , m_observer(observer)
{}

size_t McpServer::active_sessions() const{
    std::lock_guard<Mutex> lg(m_lock);
    return m_sessions.size();
}

void McpServer::report_sessions_ended(size_t count){
    if (m_observer == nullptr){
        return;
    }
    for (size_t c = 0; c < count; c++){
        m_observer->on_session_ended();
    }
}

void McpServer::expire_idle_sessions(){
    size_t expired = 0;
    {
        std::lock_guard<Mutex> lg(m_lock);
        Clock::time_point now = Clock::now();
        for (auto iter = m_sessions.begin(); iter != m_sessions.end();){
            if (now - iter->second.last_seen > m_config.session_idle_timeout){
                iter = m_sessions.erase(iter);
                expired++;
            }else{
                ++iter;
            }
        }
    }
    if (expired > 0){
        m_logger.log("[AgentServer] Agent session(s) ended after being idle: " + std::to_string(expired), COLOR_BLUE);
        report_sessions_ended(expired);
    }
}


bool McpServer::is_allowed_host(const std::string& host) const{
    if (is_local_host_name(host)){
        return true;
    }
    std::string name = to_lower(host_without_port(host));
    for (const std::string& allowed : m_config.allowed_hosts){
        if (!allowed.empty() && name == to_lower(host_without_port(allowed))){
            return true;
        }
    }
    return false;
}

bool McpServer::check_access(const Request& request, Response& response) const{
    //  A web page can make the browser send requests here. Browsers always send
    //  Origin with those; MCP clients generally don't send one at all.
    const std::string origin = request.header("origin");
    if (!origin.empty()){
        size_t scheme_end = origin.find("://");
        std::string host = scheme_end == std::string::npos ? "" : origin.substr(scheme_end + 3);
        if (!is_local_host_name(host)){
            m_logger.log("[AgentServer] Rejected request from web origin: " + origin, COLOR_RED);
            set_text(response, 403, "Requests from web pages are not allowed.\n");
            return false;
        }
    }

    //  DNS rebinding: a remote site's domain resolving to this machine still
    //  carries that domain in the Host header. HTTP/1.1 requires the header.
    const std::string host = request.header("host");
    if (host.empty()){
        m_logger.log("[AgentServer] Rejected request without a Host header.", COLOR_RED);
        set_text(response, 400, "Missing Host header.\n");
        return false;
    }
    if (!is_allowed_host(host)){
        m_logger.log("[AgentServer] Rejected request for host: " + host, COLOR_RED);
        set_text(
            response, 403,
            "Invalid Host header. Add this host name to \"Allowed Host Names\" in the "
            "Agent API settings if it is how your agent reaches this computer.\n"
        );
        return false;
    }

    const std::string authorization = request.header("authorization");
    if (m_config.access_token.empty() ||
        !constant_time_equals(authorization, "Bearer " + m_config.access_token)
    ){
        m_logger.log("[AgentServer] Rejected request without a valid access token.", COLOR_RED);
        set_json(response, 401, rpc_error(nullptr, INVALID_REQUEST,
            "Missing or wrong access token. Send \"Authorization: Bearer <token>\" "
            "with the token from SerialPrograms' Agent API settings."
        ));
        return false;
    }
    return true;
}


void McpServer::handle(const Request& request, Response& response){
    if (request.path != "/mcp" && request.path != "/mcp/"){
        set_text(response, 404, "Not found. The MCP endpoint is /mcp.\n");
        return;
    }
    if (!check_access(request, response)){
        return;
    }
    expire_idle_sessions();
    if (m_observer != nullptr){
        m_observer->on_request();
    }

    const std::string session_id = request.header("mcp-session-id");

    if (request.method == "DELETE"){
        {
            std::lock_guard<Mutex> lg(m_lock);
            if (session_id.empty() || m_sessions.erase(session_id) == 0){
                set_text(response, 404, "Session not found.\n");
                return;
            }
        }
        m_logger.log("[AgentServer] Agent disconnected.", COLOR_BLUE);
        report_sessions_ended(1);
        set_text(response, 200, "Session ended.\n");
        return;
    }
    if (request.method != "POST"){
        //  GET would open a server-to-client event stream, which this server doesn't offer.
        set_text(response, 405, "Use POST.\n");
        response.headers.emplace_back("Allow", "POST, DELETE");
        return;
    }

    std::string content_type = to_lower(request.header("content-type"));
    if (!content_type.empty() && !content_type.starts_with("application/json")){
        set_text(response, 415, "Content-Type must be application/json.\n");
        return;
    }

    if (!session_id.empty()){
        std::lock_guard<Mutex> lg(m_lock);
        auto iter = m_sessions.find(session_id);
        if (iter == m_sessions.end()){
            //  The spec's signal for "session expired; initialize again".
            set_json(response, 404, rpc_error(nullptr, INVALID_REQUEST, "Session not found."));
            return;
        }
        iter->second.last_seen = Clock::now();
    }

    json body;
    try{
        body = json::parse(request.body);
    }catch (const json::parse_error&){
        set_json(response, 400, rpc_error(nullptr, PARSE_ERROR, "Parse error: the body is not valid JSON."));
        return;
    }

    std::string new_session_id;
    json reply;
    if (body.is_array()){
        //  JSON-RPC batch (protocol 2025-03-26).
        if (body.empty()){
            set_json(response, 400, rpc_error(nullptr, INVALID_REQUEST, "Empty batch."));
            return;
        }
        reply = json::array();
        for (const json& message : body){
            json message_reply = handle_message(message, new_session_id);
            if (!message_reply.is_null()){
                reply.push_back(std::move(message_reply));
            }
        }
        if (reply.empty()){
            reply = nullptr;
        }
    }else{
        reply = handle_message(body, new_session_id);
    }

    if (reply.is_null()){
        response.status = 202;      //  only notifications/responses: nothing to return
    }else{
        set_json(response, 200, reply);
    }
    if (!new_session_id.empty()){
        response.headers.emplace_back("Mcp-Session-Id", new_session_id);
    }
}


json McpServer::handle_message(const json& message, std::string& new_session_id){
    if (!message.is_object() || message.value("jsonrpc", "") != "2.0"){
        return rpc_error(nullptr, INVALID_REQUEST, "Not a JSON-RPC 2.0 message.");
    }
    auto method_iter = message.find("method");
    if (method_iter == message.end()){
        return nullptr;     //  a response to a server request; this server sends none
    }
    if (!method_iter->is_string()){
        return rpc_error(message.value("id", json()), INVALID_REQUEST, "\"method\" must be a string.");
    }
    const std::string method = method_iter->get<std::string>();

    if (!message.contains("id")){
        //  Notification, e.g. notifications/initialized or notifications/cancelled.
        return nullptr;
    }
    const json& id = message["id"];
    json params = message.value("params", json::object());

    try{
        if (method == "initialize"){
            return rpc_result(id, handle_initialize(params, new_session_id));
        }
        if (method == "ping"){
            return rpc_result(id, json::object());
        }
        if (method == "tools/list"){
            return rpc_result(id, {{"tools", m_definitions.tools_list()}});
        }
        if (method == "tools/call"){
            if (!params.is_object() || !params.contains("name") || !params["name"].is_string()){
                return rpc_error(id, INVALID_PARAMS, "tools/call needs a \"name\".");
            }
            std::string name = params["name"].get<std::string>();
            if (m_definitions.find(name) == nullptr){
                m_logger.log("[AgentServer] Unknown tool: " + name, COLOR_RED);
                return rpc_error(id, INVALID_PARAMS, "Unknown tool: " + name);
            }
            return rpc_result(id, handle_tools_call(params));
        }
    }catch (const std::exception& e){
        m_logger.log(std::string("[AgentServer] Error handling ") + method + ": " + e.what(), COLOR_RED);
        return rpc_error(id, INTERNAL_ERROR, std::string("Internal error: ") + e.what());
    }

    //  Includes "server/discover" (protocol 2026-07-28): "method not found" tells
    //  newer clients to fall back to the initialize handshake.
    return rpc_error(id, METHOD_NOT_FOUND, "Method not found: " + method);
}


json McpServer::handle_initialize(const json& params, std::string& new_session_id){
    std::string requested = params.is_object() ? params.value("protocolVersion", "") : "";
    const std::vector<std::string>& supported = supported_protocol_versions();
    std::string version = supported.front();
    for (const std::string& v : supported){
        if (v == requested){
            version = v;
        }
    }

    std::string client = "unknown client";
    if (params.is_object() && params.contains("clientInfo") && params["clientInfo"].is_object()){
        const json& info = params["clientInfo"];
        client = info.value("name", "unknown client") + " " + info.value("version", "");
    }

    new_session_id = random_hex(16);
    size_t evicted = 0;
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_sessions[new_session_id] = Session{++m_session_counter, Clock::now()};
        while (m_sessions.size() > MAX_SESSIONS){
            auto oldest = m_sessions.begin();
            for (auto iter = m_sessions.begin(); iter != m_sessions.end(); ++iter){
                if (iter->second.serial < oldest->second.serial){
                    oldest = iter;
                }
            }
            m_sessions.erase(oldest);
            evicted++;
        }
    }
    m_logger.log("[AgentServer] Agent connected: " + client + " (protocol " + version + ")", COLOR_BLUE);
    report_sessions_ended(evicted);
    if (m_observer != nullptr){
        m_observer->on_session_started(client);
    }

    return {
        {"protocolVersion", version},
        {"capabilities", {{"tools", {{"listChanged", false}}}}},
        {"serverInfo", {
            {"name", m_definitions.server_name()},
            {"version", m_config.server_version},
        }},
        {"instructions", m_definitions.instructions()},
    };
}


json McpServer::handle_tools_call(const json& params){
    const AgentToolDefinition& tool = *m_definitions.find(params["name"].get<std::string>());
    json arguments = params.value("arguments", json::object());
    if (arguments.is_null()){
        arguments = json::object();
    }

    //  Log every call as the agent sent it, before validation, so rejected
    //  calls show up too.
    m_logger.log("[AgentServer] Tool call: " + tool.name + " " + arguments_for_log(arguments), COLOR_BLUE);
    if (m_observer != nullptr){
        m_observer->on_tool_call(tool.name, arguments);
    }

    std::string error = m_definitions.validate_arguments(tool, arguments);
    McpToolResult result;
    auto start = Clock::now();
    if (!error.empty()){
        //  A tool error (not a protocol error), so the agent can read it and retry.
        result = McpToolResult::error("Invalid arguments for " + tool.name + ": " + error);
    }else{
        arguments = AgentToolDefinitions::with_defaults(tool, arguments);
        try{
            result = m_handler.call_tool(tool.name, arguments);
        }catch (const std::exception& e){
            result = McpToolResult::error(e.what());
        }
    }
    auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    std::string summary = "[AgentServer] " + tool.name + (result.is_error ? " failed" : " done") + " (" + std::to_string(millis) + " ms)";
    if (result.is_error && !result.content.empty()){
        summary += ": " + result.content.front().text;
    }
    m_logger.log(summary, result.is_error ? COLOR_RED : COLOR_DARKGREEN);
    if (m_observer != nullptr){
        m_observer->on_tool_finished(tool.name, result.is_error);
    }
    return to_json(result);
}



}
}
