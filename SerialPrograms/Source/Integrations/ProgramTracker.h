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
#include <thread>
#include <vector>
#include <map>
#include <memory>
#include "Common/Cpp/Concurrency/Mutex.h"
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "CommonFramework/Globals.h"
#include "Controllers/Joystick.h"
#include "NintendoSwitch/Controllers/NintendoSwitch_ControllerButtons.h"
#include "IntegrationsAPI.h"
#include "ProgramTrackerInterfaces.h"

namespace PokemonAutomation{

class ImageRGB32;
class VideoFeed;
class AudioFeed;



struct ProgramTrackingState{
    std::string program_name;
    std::vector<uint64_t> console_ids;
    WallClock last_state_change;
    ProgramState state;
    std::string stats;
};



class ProgramTracker{
public:
    static ProgramTracker& instance();

    std::map<uint64_t, ProgramTrackingState> all_programs();

    std::string grab_screenshot     (uint64_t console_id, std::shared_ptr<const ImageRGB32>& image);
    std::string reset_camera        (uint64_t console_id);
    std::string reset_controller    (uint64_t console_id, uint64_t controller_index);
    std::string start_program       (uint64_t program_id);
    std::string stop_program        (uint64_t program_id);


    //  Opens the program's panel as if the user had picked it from the
    //  program list, and waits up to "timeout" for it to open. Refused while
    //  a program is running or stopping (program_busy_error()). Returns "" on success, otherwise an error.
    //
    //  Call from any thread except the GUI thread (where it fails at once):
    //  the panel is opened on the GUI thread, and this waits for it. The wait
    //  ends early, with an error, if the program list goes away (the app is
    //  closing).
    std::string open_program(const std::string& identifier, std::chrono::milliseconds timeout);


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

    uint64_t add_console(uint64_t program_id, TrackableConsole& console);
    void remove_console(uint64_t console_id);
    std::optional<uint64_t> add_console(std::optional<uint64_t> program_id, TrackableConsole& console);
    void remove_console(std::optional<uint64_t> console_id);

    //  GUI thread. The program list open_program() uses, or nullptr when
    //  there is none (before the main window exists, and once it closes).
    void set_program_list(TrackableProgramList* program_list);


private:
    struct OpenRequest;

    //  open_program() without the logging.
    std::string wait_for_open_program(const std::string& identifier, std::chrono::milliseconds timeout);

    //  GUI thread: runs an open_program() request.
    void run_open_request(OpenRequest& request, const std::string& identifier);

    //  Under m_lock. The program_busy_error() of the first running or
    //  stopping program, or "" if there is none.
    std::string first_program_busy_error();


private:
    static std::string make_header(const std::string& function_name, uint64_t id);
    TrackableProgram* get_program(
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
    struct ProgramData;

    Mutex m_lock;
    uint64_t m_program_instance_counter = 0;
    uint64_t m_console_instance_counter = 0;
    std::map<uint64_t, std::unique_ptr<ProgramData>> m_programs;
    std::map<uint64_t, std::pair<TrackableConsole*, uint64_t>> m_consoles;

    TrackableProgramList* m_program_list = nullptr;
    std::thread::id m_gui_thread;   //  the thread that set m_program_list
    ConditionVariable m_open_cv;   //  an open request finished, or the program list changed
};









}
#endif
