/*  Agent Server: Default console
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The default console from Global Settings: one controller and one capture
 *  card, picked once by the user, which open_program gives to programs that
 *  have no devices chosen. These functions are pure: no Qt, no
 *  ProgramTracker and no hardware.
 */

#ifndef PokemonAutomation_AgentServer_DefaultConsole_H
#define PokemonAutomation_AgentServer_DefaultConsole_H

#include <string>
#include "Common/Cpp/Json/JsonObject.h"

namespace PokemonAutomation{
namespace AgentServer{


//  Whether a ConsoleSetup JSON (GameConsole/Framework/ConsoleSystemOption.h)
//  has a controller / capture card chosen.
bool console_controller_is_set(const JsonValue& console_setup);
bool console_video_is_set(const JsonValue& console_setup);

//  The chosen devices from a ConsoleSetup: {"Controller": ..., "Video": ...}.
//  Unset or missing devices are left out, so this is empty when neither is set.
JsonObject console_setup_devices(const JsonValue& console_setup);

//  One line for the settings page:
//  "Default console: none" or
//  "Default console: controller <interface> (<device>), capture card <type> (<device>)".
std::string describe_default_console(const JsonValue& default_console);


}
}
#endif