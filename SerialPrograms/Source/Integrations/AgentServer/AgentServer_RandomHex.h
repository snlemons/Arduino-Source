/*  Agent Server: Random Hex
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  Random strings for MCP session IDs and generated access tokens.
 */

#ifndef PokemonAutomation_AgentServer_RandomHex_H
#define PokemonAutomation_AgentServer_RandomHex_H

#include <stddef.h>
#include <string>

namespace PokemonAutomation{
namespace AgentServer{


//  `bytes` random bytes from std::random_device, as lower-case hex.
//  Thread-safe.
std::string random_hex(size_t bytes);


}
}
#endif
