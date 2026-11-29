/*  Config Option Changes
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *      Changes some of a set of options by name, all or nothing, from JSON in
 *  the form the options are saved in. Used by integrations that set a
 *  program's options (the agent API).
 *
 */

#ifndef PokemonAutomation_Options_ConfigOptionChanges_H
#define PokemonAutomation_Options_ConfigOptionChanges_H

#include <functional>
#include <string>
#include <vector>

namespace PokemonAutomation{

class ConfigOption;
class JsonObject;


//  Changes "options" as "changes" says, all or nothing.
//
//  "options" is a set of options (a BatchOption, e.g. a program's options):
//  its to_json() is an object keyed by option name, the form it is saved in.
//  "changes" holds some of those keys with new values in the same form. A key
//  whose current and new values are both objects (a group of options, or an
//  option saved as an object) changes only the keys it names, recursively;
//  any other value replaces the option's value.
//
//  ConfigOption::load_json() ignores or clamps values it can't use, and
//  there is no way to check a value without loading it. So each change is
//  loaded and read back: an option that doesn't then hold the value it was
//  given rejects it. The changes are also rejected if they make the options
//  invalid with an error they didn't have before, as "check_validity" says,
//  or, if it is empty, options.check_validity(). "check_validity" is the
//  whole check, including the options' own: e.g. ProgramInstance::check_validity(),
//  which can add rules across options.
//
//  Returns one error per unknown or rejected option, naming it as a path
//  (e.g. "GROUP.KEY"); a validity failure is one error naming the changed
//  options. If there are any errors, or loading throws, the options are put
//  back as they were: the top-level options the changes named and any other
//  whose saved form changed (e.g. through a listener), or, if that doesn't
//  restore them, all of them.
//
//  Not thread-safe with other changes to "options": run it where the user's
//  edits run (the GUI thread), so nothing sees a half-applied change.
std::vector<std::string> apply_option_changes(
    ConfigOption& options,
    const JsonObject& changes,
    const std::function<std::string()>& check_validity
);


}
#endif
