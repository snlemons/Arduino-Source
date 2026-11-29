/*  Agent Server: Backend
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The narrow interface every agent tool is written against, and the single
 *  test seam of the Agent API:
 *  - Production: AgentServer_ProgramBackend.h, which goes through the app's
 *    program lists (and, in later tools, the program tracker and main window).
 *  - Tests: AgentServer_FakeBackend.h, with fake programs.
 *
 *  Tools (AgentServer_Tools.cpp) turn a tool call into calls on this interface
 *  and its answers into the tool's JSON result. The backend knows nothing about
 *  MCP or JSON-RPC.
 *
 *  Growing it: each new capability (open a program, status, start/stop/wait,
 *  options, screenshot/OCR/inputs, locations, program output, ...) is a new
 *  pure virtual method with its own small value types, added next to the ones
 *  below. Existing methods don't change shape.
 *
 *  Contract for implementations:
 *  - Methods are called on HTTP handler threads (thread-pool threads), possibly
 *    several at once, so they must be thread-safe.
 *  - They may block, but must not wait indefinitely on the GUI thread: the
 *    service is stopped from the GUI thread on exit, and stopping waits for the
 *    tool calls in flight. Use a timeout or a cancellable wait.
 *  - Report failures the agent should see and react to (unknown program, a
 *    program is running, ...) by throwing AgentToolError with a message written
 *    for the agent. Any other exception is reported as a tool error too.
 */

#ifndef PokemonAutomation_AgentServer_Backend_H
#define PokemonAutomation_AgentServer_Backend_H

#include <stdexcept>
#include <string>
#include <vector>

namespace PokemonAutomation{
namespace AgentServer{


//  A failure the agent should read and react to.
class AgentToolError : public std::runtime_error{
public:
    using std::runtime_error::runtime_error;
};


//  One program in the app's program lists.
struct AgentProgramInfo{
    std::string identifier;     //  e.g. "PokemonLZA:ShinyHunt-BenchSit". Unique; how tools name a program.
    std::string display_name;   //  e.g. "Bench Sit"
    std::string category;       //  the program's category, e.g. "Pokémon LZA"
    std::string section;        //  the heading it is listed under, e.g. "Shiny Hunting"; may be empty
};


class AgentBackend{
public:
    virtual ~AgentBackend() = default;

    //  Every program the user can open from the program lists, in list order.
    virtual std::vector<AgentProgramInfo> list_programs() const = 0;
};



}
}
#endif
