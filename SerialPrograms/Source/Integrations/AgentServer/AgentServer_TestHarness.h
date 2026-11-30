/*  Agent Server: Test Harness
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  End-to-end tests of the Agent API run the real agent service (HTTP + MCP +
 *  tools) with the fake backend on a free loopback port, and call it the way
 *  an agent does: an MCP client speaking JSON-RPC over HTTP (initialize,
 *  notifications/initialized, tools/list, tools/call), with the bearer token,
 *  session ID and protocol-version headers. Tests assert on the replies and on
 *  what the fake backend saw, never on the service's internals.
 *
 *  Writing a test: see AgentServer_Tests.cpp. Each test builds an
 *  `AgentServiceFixture` and makes clients from it. Harness helpers throw
 *  `std::runtime_error` with a readable message when something is off;
 *  `run_agent_test()` turns that into a failed UnitTestResult.
 *
 *  How to run: see README.md in this folder.
 */

#ifndef PokemonAutomation_AgentServer_TestHarness_H
#define PokemonAutomation_AgentServer_TestHarness_H

#include <stdint.h>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "3rdParty-Core/nlohmann/json.hpp"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Logging/AbstractLogger.h"
#include "Common/Cpp/TestRunners/UnitTest.h"
#include "AgentServer_FakeBackend.h"
#include "AgentServer_Service.h"

namespace PokemonAutomation{
    class ThreadPool;
namespace AgentServer{


//  The access token the fixture's service is started with.
extern const std::string TEST_ACCESS_TOKEN;

//  The contents of AgentInputTestCases.json, embedded at build time.
const std::string& agent_input_test_cases_json_text();


//  Throws std::runtime_error(message) if `condition` is false.
void test_check(bool condition, const std::string& message);


//  Keeps every line it logs (and passes it on), so tests can check the log.
class CapturingLogger : public Logger{
public:
    explicit CapturingLogger(Logger& forward_to);

    using Logger::log;
    virtual void log(const std::string& msg, Color color, LogLevel level) override;

    std::vector<std::string> lines() const;
    bool contains(const std::string& text) const;

private:
    Logger& m_forward_to;
    mutable Mutex m_lock;
    std::vector<std::string> m_lines;
};


//  A raw TCP connection to the service on 127.0.0.1. Collects every byte it
//  receives until the server closes the connection.
class TestConnection{
public:
    explicit TestConnection(ThreadPool& thread_pool);
    ~TestConnection();

    void connect(uint16_t port);    //  throws if it can't connect
    void send_all(const std::string& bytes);
    std::string receive_until_closed();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};


struct HttpReply{
    int status = 0;
    std::map<std::string, std::string> headers;    //  names lower-cased
    std::string body;

    //  The body as JSON. Throws if it isn't JSON.
    nlohmann::json json_body() const;
};


//  An MCP client for one session. Each request uses a new connection.
class McpTestClient{
public:
    McpTestClient(ThreadPool& thread_pool, uint16_t port, std::string access_token);

    //  Extra or replaced request headers, by lower-case name, e.g. "host" or
    //  "origin". An empty value leaves the header out (e.g. "authorization").
    std::map<std::string, std::string> headers;

    //  One raw HTTP request to /mcp. Throws if no complete reply arrives.
    HttpReply request(const std::string& method, const std::string& body);

    //  POST one JSON-RPC message.
    HttpReply post(const nlohmann::json& message);

    //  The MCP steps. Each checks the protocol-level reply (HTTP status, JSON-RPC
    //  envelope) and returns the JSON-RPC "result".
    nlohmann::json initialize(const std::string& client_name = "agent-server-test");    //  + notifications/initialized
    nlohmann::json list_tools();    //  the "tools" array
    nlohmann::json call_tool(const std::string& name, const nlohmann::json& arguments = nlohmann::json::object());
    void end_session();             //  DELETE

    const std::string& session_id() const{ return m_session_id; }

private:
    nlohmann::json rpc(const std::string& method, const nlohmann::json& params);

private:
    ThreadPool& m_thread_pool;
    const uint16_t m_port;
    const std::string m_access_token;
    std::string m_session_id;
    std::string m_protocol_version;
    int m_next_id = 1;
};


//  Start `service` with `config` on a free loopback port (a random one, retried
//  if taken), ignoring `config.port`. Throws if it doesn't start.
void start_on_free_port(AgentService& service, AgentServiceConfig config);


//  A running agent service with a fake backend on a free loopback port.
struct AgentServiceFixture{
    //  127.0.0.1, TEST_ACCESS_TOKEN.
    static AgentServiceConfig default_config();

    //  Starts the service; throws if it doesn't start.
    AgentServiceFixture(Logger& test_logger, ThreadPool& thread_pool, AgentServiceConfig config = default_config());

    uint16_t port() const;
    McpTestClient make_client() const;

    ThreadPool& thread_pool;
    CapturingLogger logger;
    FakeAgentBackend backend;
    AgentService service;
};


//  The test server for clients outside this process (e.g. the official-client
//  check, agent_mcp_client_check.py): runs the service with the fake backend on
//  a free loopback port, prints "AGENT_TEST_SERVER_READY port=<port>
//  token=<token>" on stdout, and serves until stdin is closed or reads "quit".
//  The fake's list_programs takes `list_programs_delay` per call, so clients
//  can overlap calls. Returns the process exit code.
int run_agent_test_server(Logger& logger, ThreadPool& thread_pool, std::chrono::milliseconds list_programs_delay);


//  Runs `test`, turning exceptions into a failed result.
UnitTestResult run_agent_test(const std::function<void()>& test);


//  A test case: `body` runs with the test runner's logger and the pool, and
//  fails by throwing (e.g. through `test_check()`).
using AgentTestFunction = void (*)(Logger& logger, ThreadPool& thread_pool);

class AgentServerTest : public UnitTest{
public:
    AgentServerTest(std::string name, ThreadPool& thread_pool, AgentTestFunction body);
    virtual UnitTestResult run(Logger& logger, CancellableScope& scope) const override;

private:
    ThreadPool& m_thread_pool;
    AgentTestFunction m_body;
};



}
}
#endif
