/*  Agent Server: Default console
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The default console from Global Settings: a controller, a capture card and
 *  an audio input, picked once by the user. open_program fills it into a
 *  program device by device, for each one the program has not chosen.
 *  These functions are pure: no Qt, no ProgramTracker and no hardware.
 */

#ifndef PokemonAutomation_AgentServer_DefaultConsole_H
#define PokemonAutomation_AgentServer_DefaultConsole_H

#include <string>
#include "Common/Cpp/Json/JsonObject.h"

namespace PokemonAutomation{
namespace AgentServer{


//  Whether a ConsoleSetup JSON (GameConsole/Framework/ConsoleSystemOption.h)
//  has a controller / capture card / audio input chosen.
bool console_controller_is_set(const JsonValue& console_setup);
bool console_video_is_set(const JsonValue& console_setup);
bool console_audio_is_set(const JsonValue& console_setup);

//  The chosen devices from a ConsoleSetup: {"Controller": ..., "Video": ..., "Audio": ...}.
//  Unset or missing devices are left out, so this is empty when none is set.
JsonObject console_setup_devices(const JsonValue& console_setup);

//  The devices to copy from "default_console" into a program's ConsoleSetup
//  ("current"): only those the program hasn't chosen. Empty when there is
//  nothing to fill - the program has them all chosen, or the default has none.
JsonObject missing_console_devices(const JsonValue& current, const JsonValue& default_console);

//  One line for the settings page:
//  "Default console: none" or
//  "Default console: controller <interface> (<device>), capture card <type> (<device>), audio <type> (<device>)".
std::string describe_default_console(const JsonValue& default_console);


}
}
#endif