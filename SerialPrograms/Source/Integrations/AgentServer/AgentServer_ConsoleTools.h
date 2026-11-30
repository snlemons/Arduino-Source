/*  Agent Server: Console Tools
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The tools that observe and drive the open program's console, from
 *  upstream draft PR #1519: switch_status, screenshot, wait_and_observe,
 *  read_text, press_buttons, move_stick, run_inputs,
 *  cancel_all_commands_blocking and get_logs. AgentServer_Tools.cpp lists
 *  them in its tool table.
 *
 *  Direct inputs follow the controller arbitration rules (see
 *  AgentServer_InputControl.h): they are sent only while the open program
 *  isn't running or stopping and the user doesn't have control, at most
 *  MAX_INPUT_MS (AgentServer_InputSteps.h) per call, and
 *  cancel_all_commands_blocking always ends them.
 */

#ifndef PokemonAutomation_AgentServer_ConsoleTools_H
#define PokemonAutomation_AgentServer_ConsoleTools_H

#include <stddef.h>
#include "3rdParty-Core/nlohmann/json.hpp"
#include "AgentServer_McpServer.h"

namespace PokemonAutomation{
namespace AgentServer{

class AgentBackend;


//  Screenshots are scaled down to DEFAULT_SCREENSHOT_WIDTH, unless a
//  screenshot call asks for another width (at most 1920, AgentTools.json),
//  and then further, to no less than MIN_SCREENSHOT_WIDTH, until their
//  base64 PNG is at most MAX_SCREENSHOT_BASE64 characters.
inline constexpr size_t DEFAULT_SCREENSHOT_WIDTH = 1280;
inline constexpr size_t MIN_SCREENSHOT_WIDTH = 64;
inline constexpr size_t MAX_SCREENSHOT_BASE64 = 3000000;


McpToolResult tool_switch_status(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_screenshot(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_wait_and_observe(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_read_text(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_press_buttons(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_move_stick(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_run_inputs(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_cancel_all_commands_blocking(AgentBackend& backend, const nlohmann::json& arguments);
McpToolResult tool_get_logs(AgentBackend& backend, const nlohmann::json& arguments);



}
}
#endif
