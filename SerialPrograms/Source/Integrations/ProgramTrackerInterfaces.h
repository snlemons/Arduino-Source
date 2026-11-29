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
#include <string>
#include "Common/Cpp/Time.h"
#include "CommonFramework/Globals.h"

namespace PokemonAutomation{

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

class TrackableProgram{
public:
    virtual const std::string& identifier() const = 0;
    virtual WallClock last_state_change() const = 0;
    virtual ProgramState current_state() const = 0;
    virtual std::string current_stats() const = 0;

    virtual void async_start() = 0;
    virtual void async_stop() = 0;
};

//  Another program can't be opened while the open one is running or
//  stopping. Returns the error that says so, or "" if "state" allows it.
std::string program_busy_error(const std::string& identifier, ProgramState state);

//  Why the GUI thread can't open a program now: it is inside a nested event
//  loop (see TrackableProgramList::open_program()).
extern const std::string NESTED_EVENT_LOOP_ERROR;


//  The program list the user opens programs from (the main window).
class TrackableProgramList{
public:
    //  Any thread. Queues "task" to run on the GUI thread and returns at once.
    //  The task never runs if the program list goes away first.
    virtual void post_to_gui_thread(std::function<void()> task) = 0;

    //  GUI thread only. Opens the program's panel as if the user had picked
    //  it from the program list. Returns "" on success, otherwise an error:
    //  NESTED_EVENT_LOOP_ERROR when called from inside a nested event loop
    //  (a modal dialog box, a native file dialog, processEvents()), whose
    //  code may be using the panel that would be replaced.
    virtual std::string open_program(const std::string& identifier) = 0;
};




}
#endif
