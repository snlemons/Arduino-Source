/*  Globals
 *
 *  From: https://github.com/PokemonAutomation/
 *
 */

#ifndef PokemonAutomation_Globals_H
#define PokemonAutomation_Globals_H

#include <string>

namespace PokemonAutomation{

extern const bool IS_BETA_VERSION;

extern const int PROGRAM_VERSION_MAJOR;
extern const int PROGRAM_VERSION_MINOR;
extern const int PROGRAM_VERSION_PATCH;
extern const std::string PROGRAM_VERSION_BASE;
extern const std::string PROGRAM_VERSION;

extern const std::string PROGRAM_NAME;

extern const std::string ONLINE_DOC_URL_BASE;
extern const std::string PROJECT_SOURCE_URL;
extern const std::string RESOURCES_URL_BASE;

extern const std::string GITHUB_LINK_TEXT;
extern const std::string GITHUB_LINK_URL;

extern const std::string DISCORD_LINK_TEXT;
extern const std::string DISCORD_LINK_URL_PROGRAM;
extern const std::string DISCORD_LINK_URL_EMBED;
extern const std::string DISCORD_LINK_URL_SDK;

extern const std::string COMPILER_VERSION;

extern const size_t LOG_HISTORY_LINES;


enum class ProgramState{
    NOT_READY,
    STOPPED,
    RUNNING,
    STOPPING,
};
//  "not_ready", "stopped", "running" or "stopping".
const char* program_state_name(ProgramState state);
//  Another program can't be opened while the open one is running or
//  stopping. Returns the error that says so, or "" if "state" allows it.
std::string program_busy_error(const std::string& identifier, ProgramState state);

enum class FeedbackType{
    NONE,
    OPTIONAL_,  //  Naming conflict with macro.
    REQUIRED,
    VIDEO_AUDIO,
};



}
#endif
