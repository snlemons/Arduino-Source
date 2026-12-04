/*  Program Tracker
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *      A singleton class that keeps track of all live programs and handles.
 *  This allows Discord integration and the agent API to safely interface with
 *  programs.
 *
 */

#ifndef PokemonAutomation_ProgramTracker_H
#define PokemonAutomation_ProgramTracker_H

#include <chrono>
#include <functional>
#include <thread>
#include <vector>
#include <map>
#include <memory>
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/ListenerSet.h"
#include "CommonFramework/Globals.h"
#include "Controllers/Joystick.h"
#include "NintendoSwitch/Controllers/NintendoSwitch_ControllerButtons.h"
#include "IntegrationsAPI.h"
#include "ProgramTrackerInterfaces.h"

namespace PokemonAutomation{

class ImageRGB32;
class Cancellable;
class VideoFeed;
class AudioFeed;



struct ProgramTrackingState{
    std::string program_name;
    std::vector<uint64_t> console_ids;
    WallClock last_state_change;
    ProgramState state;
    std::string stats;
    std::optional<ProgramStop> last_stop;
    bool controllable;      //  see set_controllable()
};



class ProgramTracker : private TrackableProgram::StateListener{
public:
    static ProgramTracker& instance();

    std::map<uint64_t, ProgramTrackingState> all_programs();

    //  The open program, with its tracker id: the newest tracked program that
    //  is controllable (see set_controllable()). The main window has one
    //  panel open, so normally one program is tracked. While a panel replaces
    //  another, both are: the new panel's program is made, and so tracked,
    //  before the old panel is closed (PanelListWidget::handle_panel_clicked(),
    //  then MainWindow::load_panel()). The tracker's ids only rise, so the
    //  highest id is the program that is open or about to be. Programs still
    //  being built or already being destroyed aren't controllable, and don't
    //  count. Nothing if no program is open.
    std::optional<std::pair<uint64_t, ProgramTrackingState>> open_program_state();

    std::string grab_screenshot     (uint64_t console_id, std::shared_ptr<const ImageRGB32>& image);
    std::string reset_camera        (uint64_t console_id);
    std::string reset_controller    (uint64_t console_id, uint64_t controller_index);

    //  Start or stop a program as its Start/Stop button does. Return "" if
    //  the program was asked, otherwise the tracker's error (e.g. no such
    //  program). The program's own answer ("", or why it didn't start or
    //  stop, e.g. invalid options) goes to "program_error" if it isn't null.
    //  stop_program() waits, without holding the tracker's lock, until the
    //  run's scope has ended: just before the program is STOPPED and records
    //  how it ended (wait for the state change to see that). A stop that
    //  lands before the run has begun returns at once. start_program()
    //  passes "check" to the program (TrackableProgram::async_start()).
    std::string start_program       (uint64_t program_id, std::string* program_error = nullptr, const PreStartCheck& check = nullptr);
    std::string stop_program        (uint64_t program_id, std::string* program_error = nullptr);


    //  Opens the program's panel as if the user had picked it from the
    //  program list, and waits up to "timeout" for it to open. Refused while
    //  a program is running or stopping (program_busy_error()). Returns "" on success, otherwise an error.
    //
    //  "default_console" is the Agent API's default console, a ConsoleSetup
    //  JSON: once the program is open, it is given the devices it hasn't
    //  chosen from it (TrackableProgram::fill_empty_console()).
    //
    //  Call from any thread except the GUI thread (where it fails at once):
    //  the panel is opened on the GUI thread, and this waits for it. The wait
    //  ends early, with an error, if the program list goes away (the app is
    //  closing).
    std::string open_program(
        const std::string& identifier,
        std::chrono::milliseconds timeout,
        const JsonValue& default_console
    );

    //  The open program's identifier and options (TrackableProgram::current_options()),
    //  read on the GUI thread, where the program can't be closed meanwhile.
    //  Waits up to "timeout" for it. Returns "" on success, otherwise an error
    //  (e.g. NO_OPEN_PROGRAM_ERROR). Call from any thread except the GUI
    //  thread, as open_program().
    std::string get_options(std::string& identifier, JsonValue& options, std::chrono::milliseconds timeout);

    //  Changes the open program's options named in "changes", all or nothing
    //  (TrackableProgram::set_options()), on the GUI thread, as the user
    //  editing them would, and waits up to "timeout" for it. Only if the open
    //  program is "open_identifier" when the change is made: otherwise
    //  nothing changes, and it returns OPEN_PROGRAM_CHANGED_ERROR. Returns "" if
    //  the changes were tried: then "errors" has one error per rejected
    //  option, and is empty if every change was made; then "identifier" and
    //  "options" are the program's, as get_options() gives them, read right
    //  after the change. Otherwise returns why nothing changed: no program
    //  is open, it is running or stopping, the GUI thread is in a nested
    //  event loop (NESTED_EVENT_LOOP_ERROR), or it didn't get to it in time.
    //
    //  Call from any thread except the GUI thread, as open_program().
    std::string set_options(
        const std::string& open_identifier,
        const JsonObject& changes,
        std::vector<std::string>& errors,
        std::string& identifier, JsonValue& options,
        std::chrono::milliseconds timeout
    );


    //  Runs "function" on the console, on this thread, without the
    //  tracker's lock. The console is kept meanwhile: removing it (its
    //  ConsoleSystemSession's destructor, e.g. its panel closing, or a
    //  multi-console program changing its number of consoles) first cancels
    //  "function"'s Cancellable, then waits for "function" to return. So
    //  pass that Cancellable to whatever may block (e.g. a controller
    //  command), which then stops waiting: e.g. a command waiting for a free
    //  slot in the controller's queue. A command still waiting for the
    //  controller's issue lock, which another command may hold (a keyboard or
    //  Discord command stuck on the full queue of a controller that doesn't
    //  answer), waits for that command first: then removing the console
    //  takes as long as tearing that controller down already does. Returns ""
    //  if it ran, otherwise the tracker's error (e.g. no such console).
    std::string run_on_console(uint64_t console_id, const std::function<void(TrackableConsole&, Cancellable&)>& function);


public:
    std::string run_controller_command(
        uint64_t console_id, uint64_t controller_index,
        Milliseconds duration,
        const char* command
    );
    std::string nsw_press_button(
        uint64_t console_id, uint64_t controller_index,
        Milliseconds duration,
        NintendoSwitch::Button button
    );
    std::string nsw_press_dpad(
        uint64_t console_id, uint64_t controller_index,
        Milliseconds duration,
        NintendoSwitch::DpadPosition position
    );
    std::string nsw_press_joystick(
        uint64_t console_id, uint64_t controller_index,
        Milliseconds duration,
        Integration::JoystickSide side,
        JoystickPosition position
    );


private:
    ProgramTracker() = default;
    ProgramTracker(const ProgramTracker&) = delete;
    void operator=(const ProgramTracker&) = delete;


public:
    uint64_t add_program(TrackableProgram& program);
    void remove_program(uint64_t program_id);

    //  start_program() and stop_program() refuse a program that isn't
    //  controllable: one that isn't fully built yet, or is being destroyed.
    //  It starts out not controllable. Setting it false waits for a start or
    //  stop in progress. Returns whether it was controllable.
    bool set_controllable(uint64_t program_id, bool controllable);

    uint64_t add_console(uint64_t program_id, TrackableConsole& console);
    void remove_console(uint64_t console_id);
    std::optional<uint64_t> add_console(std::optional<uint64_t> program_id, TrackableConsole& console);
    void remove_console(std::optional<uint64_t> console_id);

    //  GUI thread. The program list open_program() uses, or nullptr when
    //  there is none (before the main window exists, and once it closes).
    void set_program_list(TrackableProgramList* program_list);


public:
    //  Told whenever a tracked program's state changes, on the thread that
    //  changed it, which may hold that program's lock: return quickly, and
    //  don't call the program tracker or the program.
    struct StateListener{
        virtual void on_program_state_changed() = 0;
    };
    void add_state_listener(StateListener& listener);
    void remove_state_listener(StateListener& listener);

private:
    //  TrackableProgram::StateListener: a tracked program's state changed.
    virtual void on_state_changed() override;


private:
    struct GuiTask;

    //  What run_on_gui_thread()'s errors say about a request.
    struct GuiTaskText{
        std::string function;   //  e.g. "open_program", for "open_program() can't be called on the GUI thread"
        std::string cant;       //  e.g. "programs can't be opened", for "... now: the program list isn't shown"
        std::string not_done;   //  e.g. "program 'X' was not opened"
        std::string doing;      //  e.g. "opening program 'X'"
        std::string check;      //  what to do if it didn't finish, e.g. "check with program_status whether it opened"
    };

    //  Posts "task" to the GUI thread through the program list and waits up
    //  to "timeout" for it. Returns the task's result, or why it didn't run
    //  or finish, worded with "text". "precheck", if not empty, runs first,
    //  under m_lock; an error from it is returned without posting.
    //
    //  The task runs without m_lock. It may outlive this call (if it doesn't
    //  finish in time), so it must not capture the caller's locals by
    //  reference.
    std::string run_on_gui_thread(
        const GuiTaskText& text,
        const std::function<std::string()>& precheck,
        std::function<std::string(TrackableProgramList& program_list)> task,
        std::chrono::milliseconds timeout
    );

    //  open_program() without the logging.
    std::string wait_for_open_program(
        const std::string& identifier,
        std::chrono::milliseconds timeout,
        const JsonValue& default_console
    );

    //  GUI thread. Fills in what program "identifier" has none of from
    //  "default_console" (TrackableProgram::fill_empty_console()). Does nothing
    //  if it isn't the open program.
    void fill_open_console(const std::string& identifier, const JsonValue& default_console);

    //  Under m_lock. The program_busy_error() of the first running or
    //  stopping program, or "" if there is none.
    std::string first_program_busy_error();

    struct OptionsResult;

    //  GUI thread, without m_lock. Finds the open program (as
    //  open_program_state() does), runs "change" on it (if not empty), and,
    //  unless that returns an error or puts errors in "result", reads the
    //  program's identifier and options into "result". Returns "not_done" +
    //  NESTED_EVENT_LOOP_ERROR inside a nested event loop, and
    //  NO_OPEN_PROGRAM_ERROR if no program is open.
    std::string with_open_program_options(
        TrackableProgramList& program_list,
        const std::string& not_done,
        OptionsResult& result,
        const std::function<std::string(TrackableProgram& program)>& change
    );

    //  set_options() without the logging.
    std::string wait_for_set_options(
        const std::string& open_identifier,
        const JsonObject& changes,
        std::vector<std::string>& errors,
        std::string& identifier, JsonValue& options,
        std::chrono::milliseconds timeout
    );


private:
    static std::string make_header(const std::string& function_name, uint64_t id);

    //  start_program() and stop_program(): runs "action" on the program
    //  without m_lock.
    std::string run_on_program(
        const char* function_name, uint64_t program_id, std::string* program_error,
        const std::function<std::string(TrackableProgram&)>& action
    );

    struct ProgramData;
    static ProgramTrackingState tracking_state(const ProgramData& data);

    //  Under m_lock. open_program_state()'s program, or {0, nullptr}.
    std::pair<uint64_t, ProgramData*> find_open_program();

    ProgramData* get_program(
        std::string& error,
        const std::string& header,
        uint64_t program_id
    );
    TrackableConsole* get_console(
        std::string& error,
        const std::string& header,
        uint64_t console_id
    );
    ControllerSession* get_controller(
        std::string& error,
        const std::string& header,
        uint64_t console_id,
        uint64_t controller_index
    );


private:
    Mutex m_lock;
    uint64_t m_program_instance_counter = 0;
    uint64_t m_console_instance_counter = 0;
    std::map<uint64_t, std::unique_ptr<ProgramData>> m_programs;
    std::map<uint64_t, std::pair<TrackableConsole*, uint64_t>> m_consoles;
    std::multimap<uint64_t, Cancellable*> m_console_runs;   //  run_on_console() calls, by console id

    TrackableProgramList* m_program_list = nullptr;
    std::thread::id m_gui_thread;   //  the thread that set m_program_list
    ConditionVariable m_gui_task_cv;    //  a GUI task finished, or the program list changed

    ConditionVariable m_users_cv;  //  a ProgramData's "users" went down, or a run_on_console() call ended

    ListenerSet<StateListener> m_state_listeners;
};









}
#endif
