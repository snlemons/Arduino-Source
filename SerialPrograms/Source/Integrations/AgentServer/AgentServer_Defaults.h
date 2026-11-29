/*  Agent Server: Defaults
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  Where the agent service listens unless configured otherwise. Shared by
 *  the service (AgentServer_Service.h) and its Global Settings
 *  (Integrations/AgentServiceSettings.h).
 */

#ifndef PokemonAutomation_AgentServer_Defaults_H
#define PokemonAutomation_AgentServer_Defaults_H

#include <stdint.h>

namespace PokemonAutomation{
namespace AgentServer{


//  Loopback only: no other computer can connect.
inline constexpr const char* DEFAULT_BIND_ADDRESS = "127.0.0.1";
inline constexpr uint16_t DEFAULT_PORT = 8765;


}
}
#endif
