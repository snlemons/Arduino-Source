/*  Agent Server: Test Harness
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#include <atomic>
#include <cctype>
#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/Sockets/ClientSocket.h"
#include "AgentServer_TestHarness.h"

namespace PokemonAutomation{
namespace AgentServer{

using nlohmann::json;


const std::string TEST_ACCESS_TOKEN = "agent-server-test-token-0123456789";

//  Long enough for a loaded CI machine, short enough to report a hang.
const std::chrono::seconds TEST_WAIT(30);


void test_check(bool condition, const std::string& message){
    if (!condition){
        throw std::runtime_error(message);
    }
}

UnitTestResult run_agent_test(const std::function<void()>& test){
    try{
        test();
    }catch (const std::exception& e){
        return std::string(e.what());
    }
    return true;
}



AgentServerTest::AgentServerTest(std::string name, ThreadPool& thread_pool, AgentTestFunction body)
    : UnitTest(std::move(name))
    , m_thread_pool(thread_pool)
    , m_body(body)
{
    //  The service's HTTP thread plus the test's client threads.
    m_threads = 2;
}
UnitTestResult AgentServerTest::run(Logger& logger, CancellableScope&) const{
    return run_agent_test([&]{
        m_body(logger, m_thread_pool);
    });
}



CapturingLogger::CapturingLogger(Logger& forward_to)
    : m_forward_to(forward_to)
{}
void CapturingLogger::log(const std::string& msg, Color color, LogLevel level){
    {
        std::lock_guard<Mutex> lg(m_lock);
        m_lines.emplace_back(msg);
    }
    m_forward_to.log(msg, color, level);
}
std::vector<std::string> CapturingLogger::lines() const{
    std::lock_guard<Mutex> lg(m_lock);
    return m_lines;
}
bool CapturingLogger::contains(const std::string& text) const{
    std::lock_guard<Mutex> lg(m_lock);
    for (const std::string& line : m_lines){
        if (line.find(text) != std::string::npos){
            return true;
        }
    }
    return false;
}



json HttpReply::json_body() const{
    try{
        return json::parse(body);
    }catch (const json::parse_error&){
        throw std::runtime_error("HTTP " + std::to_string(status) + " reply is not JSON: " + body);
    }
}



namespace{

std::string to_lower(std::string text){
    for (char& ch : text){
        ch = (char)std::tolower((unsigned char)ch);
    }
    return text;
}

HttpReply parse_reply(const std::string& bytes){
    size_t header_end = bytes.find("\r\n\r\n");
    test_check(header_end != std::string::npos, "Incomplete HTTP reply: " + bytes);

    HttpReply reply;
    size_t line_end = bytes.find("\r\n");
    std::string status_line = bytes.substr(0, line_end);
    test_check(status_line.starts_with("HTTP/1.1 ") && status_line.size() >= 12, "Bad status line: " + status_line);
    reply.status = std::stoi(status_line.substr(9, 3));

    size_t pos = line_end + 2;
    while (pos < header_end){
        size_t end = bytes.find("\r\n", pos);
        std::string line = bytes.substr(pos, end - pos);
        pos = end + 2;
        size_t colon = line.find(':');
        test_check(colon != std::string::npos, "Bad header line: " + line);
        std::string value = line.substr(colon + 1);
        size_t start = value.find_first_not_of(' ');
        reply.headers[to_lower(line.substr(0, colon))] = start == std::string::npos ? "" : value.substr(start);
    }

    reply.body = bytes.substr(header_end + 4);
    auto length = reply.headers.find("content-length");
    test_check(length != reply.headers.end(), "The reply has no Content-Length.");
    test_check(
        reply.body.size() == (size_t)std::stoull(length->second),
        "The reply body has " + std::to_string(reply.body.size()) + " bytes, not Content-Length " + length->second
    );
    return reply;
}

}



//  The connection's state, shared with the socket's callback threads.
struct TestConnection::Impl final : private AbstractClientSocket::Listener{
    explicit Impl(ThreadPool& thread_pool)
        : socket(thread_pool)
    {
        socket.add_listener(*this);
    }
    ~Impl(){
        socket.close();
        socket.remove_listener(*this);
    }

    virtual void on_connect_finished(const std::string& error_message) override{
        std::lock_guard<Mutex> lg(lock);
        connect_finished = true;
        connect_error = error_message;
        cv.notify_all();
    }
    virtual void on_receive_data(const void* data, size_t bytes) override{
        std::lock_guard<Mutex> lg(lock);
        received.append((const char*)data, bytes);
        cv.notify_all();
    }
    virtual void on_disconnect(const std::string&) override{
        std::lock_guard<Mutex> lg(lock);
        disconnected = true;
        cv.notify_all();
    }

    Mutex lock;
    ConditionVariable cv;
    bool connect_finished = false;
    std::string connect_error;
    bool disconnected = false;
    std::string received;

    ClientSocket socket;
};

TestConnection::TestConnection(ThreadPool& thread_pool)
    : m_impl(std::make_unique<Impl>(thread_pool))
{}
TestConnection::~TestConnection() = default;

void TestConnection::connect(uint16_t port){
    Impl& data = *m_impl;
    data.socket.connect("127.0.0.1", port);
    std::unique_lock<Mutex> lg(data.lock);
    bool finished = data.cv.wait_for(lg, TEST_WAIT, [&data]{
        return data.connect_finished;
    });
    test_check(finished, "Timed out connecting to the agent service.");
    test_check(data.connect_error.empty(), "Unable to connect to the agent service: " + data.connect_error);
}

void TestConnection::send_all(const std::string& bytes){
    size_t total = 0;
    while (total < bytes.size()){
        size_t sent = m_impl->socket.send(bytes.data() + total, bytes.size() - total);
        test_check(sent != 0, "Unable to send the request.");
        total += sent;
    }
}

std::string TestConnection::receive_until_closed(){
    Impl& data = *m_impl;
    std::unique_lock<Mutex> lg(data.lock);
    bool closed = data.cv.wait_for(lg, TEST_WAIT, [&data]{
        return data.disconnected;
    });
    test_check(closed, "Timed out waiting for the reply. Received so far: " + data.received);
    return data.received;
}



McpTestClient::McpTestClient(ThreadPool& thread_pool, uint16_t port, std::string access_token)
    : m_thread_pool(thread_pool)
    , m_port(port)
    , m_access_token(std::move(access_token))
{}

HttpReply McpTestClient::request(const std::string& method, const std::string& body){
    std::map<std::string, std::string> all_headers{
        {"host", "127.0.0.1:" + std::to_string(m_port)},
        {"authorization", "Bearer " + m_access_token},
        {"content-type", "application/json"},
        {"accept", "application/json, text/event-stream"},
    };
    if (!m_session_id.empty()){
        all_headers["mcp-session-id"] = m_session_id;
    }
    if (!m_protocol_version.empty()){
        all_headers["mcp-protocol-version"] = m_protocol_version;
    }
    for (const auto& item : headers){
        all_headers[item.first] = item.second;
    }

    std::string bytes = method + " /mcp HTTP/1.1\r\n";
    for (const auto& item : all_headers){
        if (!item.second.empty()){
            bytes += item.first + ": " + item.second + "\r\n";
        }
    }
    bytes += "Connection: close\r\n";
    bytes += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    bytes += body;

    TestConnection connection(m_thread_pool);
    connection.connect(m_port);
    connection.send_all(bytes);
    return parse_reply(connection.receive_until_closed());
}

HttpReply McpTestClient::post(const json& message){
    return request("POST", message.dump());
}

json McpTestClient::rpc(const std::string& method, const json& params){
    int id = m_next_id++;
    HttpReply reply = post({
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", method},
        {"params", params},
    });
    test_check(reply.status == 200, method + ": expected HTTP 200, got " + std::to_string(reply.status) + ": " + reply.body);
    json body = reply.json_body();
    test_check(body.value("jsonrpc", "") == "2.0", method + ": not a JSON-RPC 2.0 reply: " + reply.body);
    test_check(body.contains("id") && body["id"] == id, method + ": the reply has the wrong id: " + reply.body);
    test_check(!body.contains("error"), method + ": JSON-RPC error: " + reply.body);
    test_check(body.contains("result") && body["result"].is_object(), method + ": no result: " + reply.body);
    if (method == "initialize"){
        auto session = reply.headers.find("mcp-session-id");
        test_check(session != reply.headers.end() && !session->second.empty(), "initialize: no Mcp-Session-Id header.");
        m_session_id = session->second;
    }
    return body["result"];
}

json McpTestClient::initialize(const std::string& client_name){
    json result = rpc("initialize", {
        {"protocolVersion", "2025-06-18"},
        {"capabilities", json::object()},
        {"clientInfo", {{"name", client_name}, {"version", "1.0"}}},
    });
    test_check(result.contains("protocolVersion") && result["protocolVersion"].is_string(), "initialize: no protocolVersion.");
    m_protocol_version = result["protocolVersion"].get<std::string>();

    HttpReply reply = post({
        {"jsonrpc", "2.0"},
        {"method", "notifications/initialized"},
    });
    test_check(reply.status == 202, "notifications/initialized: expected HTTP 202, got " + std::to_string(reply.status));
    return result;
}

json McpTestClient::list_tools(){
    json result = rpc("tools/list", json::object());
    test_check(result.contains("tools") && result["tools"].is_array(), "tools/list: no tools array.");
    return result["tools"];
}

json McpTestClient::call_tool(const std::string& name, const json& arguments){
    json result = rpc("tools/call", {
        {"name", name},
        {"arguments", arguments},
    });
    test_check(result.contains("content") && result["content"].is_array(), "tools/call " + name + ": no content array.");
    test_check(result.contains("isError") && result["isError"].is_boolean(), "tools/call " + name + ": no isError.");
    return result;
}

void McpTestClient::end_session(){
    HttpReply reply = request("DELETE", "");
    test_check(reply.status == 200, "DELETE: expected HTTP 200, got " + std::to_string(reply.status));
    m_session_id.clear();
}



void start_on_free_port(AgentService& service, AgentServiceConfig config){
    static Mutex lock;
    static std::mt19937 rng(std::random_device{}());
    std::string error;
    for (int attempt = 0; attempt < 8; attempt++){
        {
            std::lock_guard<Mutex> lg(lock);
            config.port = (uint16_t)(40000 + rng() % 20000);
        }
        error = service.start(config);
        if (error.empty()){
            return;
        }
    }
    throw std::runtime_error("The agent service did not start: " + error);
}

AgentServiceConfig AgentServiceFixture::default_config(){
    AgentServiceConfig config;
    config.bind_address = "127.0.0.1";
    config.mcp.access_token = TEST_ACCESS_TOKEN;
    config.mcp.server_version = "test";
    return config;
}

AgentServiceFixture::AgentServiceFixture(Logger& test_logger, ThreadPool& p_thread_pool, AgentServiceConfig config)
    : thread_pool(p_thread_pool)
    , logger(test_logger)
    , service(logger, thread_pool, backend)
{
    start_on_free_port(service, std::move(config));
}

uint16_t AgentServiceFixture::port() const{
    return service.status().port;
}

McpTestClient AgentServiceFixture::make_client() const{
    return McpTestClient(thread_pool, port(), TEST_ACCESS_TOKEN);
}



int run_agent_test_server(Logger& logger, ThreadPool& thread_pool, std::chrono::milliseconds list_programs_delay){
    try{
        AgentServiceFixture fixture(logger, thread_pool);
        fixture.backend.list_programs_delay = list_programs_delay;
        std::cout
            << "AGENT_TEST_SERVER_READY port=" << fixture.port()
            << " token=" << TEST_ACCESS_TOKEN << std::endl;
        std::string line;
        while (std::getline(std::cin, line)){
            if (line == "quit"){
                break;
            }
        }
        std::cout << "AGENT_TEST_SERVER_STOPPING" << std::endl;
    }catch (const std::exception& e){
        std::cout << "AGENT_TEST_SERVER_FAILED " << e.what() << std::endl;
        return 1;
    }
    return 0;
}



}
}
