/*  Agent Server: Tests
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  End-to-end tests of the Agent API through an MCP client, against the fake
 *  backend (see AgentServer_TestHarness.h). They run in command-line test mode;
 *  how to run them is in README.md in this folder.
 */

#ifndef PokemonAutomation_AgentServer_Tests_H
#define PokemonAutomation_AgentServer_Tests_H

namespace PokemonAutomation{

class ThreadPool;
class UnitTestDatabase;

namespace AgentServer{


//  All Agent API tests. Their names start with "AgentServer - ".
//  `thread_pool` runs the service and the test clients; it must be a
//  long-lived, unlimited pool (e.g. `GlobalThreadPools::unlimited_normal()`).
void add_tests_AgentServer(UnitTestDatabase& database, ThreadPool& thread_pool);


}
}
#endif
