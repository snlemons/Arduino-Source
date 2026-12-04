/*  Program Tracker
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *      A singleton class that keeps track of all live programs and handles.
 *  This allows Discord integration to safely interface with programs.
 *
 */

#ifndef PokemonAutomation_ProgramTrackerInterfaces_H
#define PokemonAutomation_ProgramTrackerInterfaces_H

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "Common/Cpp/Time.h"
#include "CommonFramework/Globals.h"

namespace PokemonAutomation{

class JsonValue;
class JsonObject;
class VideoFeed;
class AudioFeed;
class ControllerSession;
class BotBaseHandle;


class TrackableConsole{
public:
    virtual VideoFeed& video_feed() noexcept = 0;
    virtual AudioFeed& audio_feed() noexcept = 0;
    virtual size_t controllers() const noexcept = 0;
    virtual ControllerSession& controller(size_t index) noexcept = 0;
};

//  How a program's run ended.
enum class ProgramStopReason{
    FINISHED,           //  It ended by itself, e.g. Bench Sit stopping on a shiny.
    STOPPED,            //  It was cancelled: by a stop request (the Stop button,
                        //  the agent API or Discord) or its panel closing.
    PROGRAM_ERROR,      //  An error ended it.
};
struct ProgramStop{
    explicit ProgramStop(ProgramStopReason p_reason, std::string p_message = "")
        : reason(p_reason)
        , message(std::move(p_message))
    {}

    ProgramStopReason reason;
    std::string message;    //  The error, or why it finished early. May be empty.
    WallClock time;         //  When it stopped. Set when the run ends.
};

//  A check a program makes just before it starts, under the lock that its
//  option changes through TrackableProgram::set_options() take too, with
//  its options as current_options() gives them: returns "" to let it start,
//  otherwise why it mustn't (which async_start() then returns). It runs on
//  the thread that asked for the start, holding the program's lock: it must
//  only look at "options" and return quickly, and must not call the program
//  or the program tracker (the program changes its state under that lock,
//  which takes the tracker's lock).
using PreStartCheck = std::function<std::string(const JsonValue& options)>;


class TrackableProgram{
public:
    //  Told whenever the program's state changes, on the thread that changed
    //  it, which may hold the program's lock: return quickly, and don't call
    //  the program.
    struct StateListener{
        virtual void on_state_changed() = 0;
    };
    virtual void add_state_listener(StateListener& listener) = 0;
    virtual void remove_state_listener(StateListener& listener) = 0;

    virtual const std::string& identifier() const = 0;
    virtual WallClock last_state_change() const = 0;
    virtual ProgramState current_state() const = 0;
    virtual std::string current_stats() const = 0;

    //  How its latest run ended. Nothing while it runs, and before its first
    //  run since its panel opened.
    virtual std::optional<ProgramStop> last_stop() const = 0;

    //  Return "" on success, otherwise why it didn't start or stop.
    //  "check", if not empty, is made before starting (see PreStartCheck).
    virtual std::string async_start(const PreStartCheck& check) = 0;
    virtual std::string async_stop() = 0;

    //  GUI thread only, where the program can't be closed meanwhile. The
    //  program's options, in the form its settings save them: an object
    //  keyed by option name. Without the console setup (controller, capture
    //  card), which isn't among them.
    virtual JsonValue current_options() const = 0;

    //  GUI thread only. Changes the options named in "changes" as
    //  apply_option_changes() does (Common/Cpp/Options/ConfigOptionChanges.h),
    //  with the program's own validity check, all or nothing, as the user
    //  editing them would. Returns why nothing was
    //  tried, program_busy_error() while the program is running or stopping,
    //  or "" otherwise: then "errors" has one error per rejected option, and
    //  is empty if every change was made.
    virtual std::string set_options(const JsonObject& changes, std::vector<std::string>& errors) = 0;

    //  GUI thread only, where the program can't be closed meanwhile. Gives the
    //  program the controller, capture card and audio input it hasn't chosen, from
    //  "default_console": a ConsoleSetup JSON of the user's default console in
    //  Global Settings' Agent API group. A device already chosen is left
    //  alone, and the choice sticks as if the user had made it. Called when
    //  the agent opens the program. Does nothing by default, and nothing for
    //  programs without a console.
    virtual void fill_empty_console(const JsonValue&){}
};

//  Another program can't be opened while the open one is running or
//  stopping. Returns the error that says so, or "" if "state" allows it.
std::string program_busy_error(const std::string& identifier, ProgramState state);

//  Why the GUI thread can't open a program or change its options now: it is
//  inside a nested event loop (see TrackableProgramList::in_nested_event_loop()).
extern const std::string NESTED_EVENT_LOOP_ERROR;

//  The error for a request about the open program while none is open.
extern const std::string NO_OPEN_PROGRAM_ERROR;

//  The error for a request about a program that is no longer the open one.
extern const std::string OPEN_PROGRAM_CHANGED_ERROR;


//  The program list the user opens programs from (the main window).
class TrackableProgramList{
public:
    //  Any thread. Queues "task" to run on the GUI thread and returns at once.
    //  The task never runs if the program list goes away first.
    virtual void post_to_gui_thread(std::function<void()> task) = 0;

    //  GUI thread only. Whether this runs inside a nested event loop (a
    //  modal dialog box, a native file dialog, processEvents()), whose code
    //  may be using what a request would replace or change.
    virtual bool in_nested_event_loop() const = 0;

    //  GUI thread only. Opens the program's panel as if the user had picked
    //  it from the program list. Returns "" on success, otherwise an error:
    //  NESTED_EVENT_LOOP_ERROR when called from inside a nested event loop
    //  (in_nested_event_loop()), whose code may be using the panel that
    //  would be replaced.
    virtual std::string open_program(const std::string& identifier) = 0;
};




}
#endif
