/*  Agent Server: Option Rules
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  Options some programs must have when an agent runs them, because the
 *  program would otherwise do something an agent mustn't: Box Sorter must
 *  do a dry run (without one, it moves Pokemon) and write its catalogue
 *  under a plain name (OUTPUT_FILE is a path relative to the output
 *  folder). The users' own runs are not affected.
 *
 *  set_options refuses changes that break a rule, as early feedback;
 *  start_program refuses to start a program whose options break one, which
 *  is the guarantee (the user, or a change made while another program was
 *  being opened, can change the options too).
 */

#ifndef PokemonAutomation_AgentServer_OptionRules_H
#define PokemonAutomation_AgentServer_OptionRules_H

#include <string>
#include <vector>
#include "3rdParty-Core/nlohmann/json.hpp"

namespace PokemonAutomation{
namespace AgentServer{


//  Whether the program "identifier" has rules.
bool has_agent_option_rules(const std::string& identifier);

//  The problem with giving option "option" of program "identifier" the
//  value "value" (in its saved form), e.g. "option 'DRY_RUN' must be true
//  for agents: ...", or "" if no rule forbids it.
std::string agent_option_problem(const std::string& identifier, const std::string& option, const nlohmann::json& value);

//  The problems with the program's options "options" (an object keyed by
//  option name, as get_options returns it), one per broken rule.
std::vector<std::string> agent_options_problems(const std::string& identifier, const nlohmann::json& options);



}
}
#endif
